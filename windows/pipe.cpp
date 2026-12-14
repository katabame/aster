#include "pipe.h"

#include "common.h"

#include <aclapi.h>
#include <sddl.h>

#include <vector>

namespace aster::win {

PipeConnection::PipeConnection(HANDLE pipe)
    : pipe_(pipe), closeEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      readEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      writeEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

PipeConnection::~PipeConnection() {
    close();
    CloseHandle(pipe_);
    CloseHandle(closeEvent_);
    CloseHandle(readEvent_);
    CloseHandle(writeEvent_);
}

void PipeConnection::close() {
    SetEvent(closeEvent_);
    CancelIoEx(pipe_, nullptr);
}

bool PipeConnection::send(const protocol::Message &message) {
    const std::string frame = protocol::encode(message);
    std::lock_guard lock(writeMutex_);
    if (WaitForSingleObject(closeEvent_, 0) == WAIT_OBJECT_0) {
        return false;
    }
    size_t offset = 0;
    while (offset < frame.size()) {
        OVERLAPPED ov{};
        ov.hEvent = writeEvent_;
        ResetEvent(writeEvent_);
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(frame.size() - offset);
        if (!WriteFile(pipe_, frame.data() + offset, chunk, &written, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) {
                return false;
            }
            if (!GetOverlappedResult(pipe_, &ov, &written, TRUE)) {
                return false;
            }
        }
        offset += written;
    }
    return true;
}

bool PipeConnection::receive(protocol::Message &message) {
    std::vector<char> buffer(16 * 1024);
    while (true) {
        std::string payload;
        bool error = false;
        if (reader_.next(payload, error)) {
            return protocol::decode(payload, message);
        }
        if (error) {
            return false;
        }
        OVERLAPPED ov{};
        ov.hEvent = readEvent_;
        ResetEvent(readEvent_);
        DWORD read = 0;
        if (!ReadFile(pipe_, buffer.data(), static_cast<DWORD>(buffer.size()), &read, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) {
                return false;
            }
            const HANDLE events[] = {readEvent_, closeEvent_};
            if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0) {
                CancelIoEx(pipe_, &ov);
                GetOverlappedResult(pipe_, &ov, &read, TRUE);
                return false;
            }
            if (!GetOverlappedResult(pipe_, &ov, &read, FALSE)) {
                return false;
            }
        }
        if (read == 0) {
            continue;
        }
        reader_.append(buffer.data(), read);
    }
}

static bool ownedByCurrentUser(HANDLE pipe) {
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr,
                        nullptr, nullptr, &descriptor) != ERROR_SUCCESS) {
        return false;
    }
    PSID self = nullptr;
    bool same = false;
    if (ConvertStringSidToSidW(userSidString().c_str(), &self)) {
        same = owner && EqualSid(owner, self);
        LocalFree(self);
    }
    LocalFree(descriptor);
    return same;
}

HANDLE connectToServer(DWORD timeoutMs) {
    const std::wstring name = pipeName();
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (true) {
        // SECURITY_IDENTIFICATION: the server cannot act as us.
        HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                  OPEN_EXISTING,
                                  FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT |
                                      SECURITY_IDENTIFICATION,
                                  nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            if (!ownedByCurrentUser(pipe)) {
                CloseHandle(pipe);
                log(L"tip", "refusing a server pipe not owned by the current user");
                return nullptr;
            }
            return pipe;
        }
        const DWORD error = GetLastError();
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            return nullptr;
        }
        if (error == ERROR_PIPE_BUSY) {
            WaitNamedPipeW(name.c_str(), static_cast<DWORD>(deadline - now));
        } else {
            Sleep(static_cast<DWORD>(std::min<ULONGLONG>(50, deadline - now)));
        }
    }
}

HANDLE createServerPipe(bool first) {
    const std::wstring sid = userSidString();
    // Owner and full access: this user; also SYSTEM. AppContainer apps (AC)
    // of this user may connect; low-integrity processes may write (LW).
    const std::wstring sddl = L"O:" + sid + L"D:P(A;;GA;;;SY)(A;;GA;;;" + sid +
                              L")(A;;GRGW;;;AC)S:(ML;;NW;;;LW)";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                                                              &descriptor, nullptr)) {
        return nullptr;
    }
    SECURITY_ATTRIBUTES sa{sizeof(sa), descriptor, FALSE};
    DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
    if (first) {
        openMode |= FILE_FLAG_FIRST_PIPE_INSTANCE;
    }
    HANDLE pipe = CreateNamedPipeW(pipeName().c_str(), openMode,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
                                       PIPE_REJECT_REMOTE_CLIENTS,
                                   PIPE_UNLIMITED_INSTANCES, 64 * 1024, 64 * 1024, 0, &sa);
    LocalFree(descriptor);
    return pipe == INVALID_HANDLE_VALUE ? nullptr : pipe;
}

} // namespace aster::win
