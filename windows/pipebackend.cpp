#include "pipebackend.h"

#include "common.h"

namespace aster::win {

namespace {

// How long a request may wait for the server to come up before the session
// gets an empty result (kana variants only) instead of hanging.
constexpr ULONGLONG kConnectGraceMs = 3000;
// What the user taught while there was no server: this much is kept.
constexpr size_t kMaxKept = 100;

ConversionResult failedResult(const ConversionRequest &request) {
    ConversionResult result;
    result.id = request.id;
    result.kind = request.kind;
    result.kana = request.kana;
    result.length = request.length;
    result.modelAvailable = false;
    return result;
}

} // namespace

PipeBackend::PipeBackend(std::wstring serverPath, ResultCallback onResult)
    : serverPath_(std::move(serverPath)), onResult_(std::move(onResult)),
      stopEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      connectedEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      thread_([this] { run(); }) {}

PipeBackend::~PipeBackend() {
    SetEvent(stopEvent_);
    {
        std::lock_guard lock(mutex_);
        if (connection_) {
            connection_->close();
        }
    }
    thread_.join();
    CloseHandle(stopEvent_);
    CloseHandle(connectedEvent_);
}

bool PipeBackend::connected() const {
    std::lock_guard lock(mutex_);
    return connection_ != nullptr;
}

bool PipeBackend::waitConnected(DWORD timeoutMs) const {
    return WaitForSingleObject(connectedEvent_, timeoutMs) == WAIT_OBJECT_0;
}

bool PipeBackend::send(const protocol::Message &message) {
    return connection_ && connection_->send(message);
}

void PipeBackend::sendOrKeep(protocol::Message message) {
    if (send(message)) {
        return;
    }
    if (connection_) {
        connection_->close(); // the reader notices and reconnects
    }
    if (kept_.size() >= kMaxKept) {
        kept_.pop_front();
    }
    kept_.push_back(std::move(message));
}

void PipeBackend::failOutstanding(std::unique_lock<std::mutex> &lock) {
    if (!outstanding_) {
        return;
    }
    ConversionResult result = failedResult(*outstanding_);
    outstanding_.reset();
    lock.unlock();
    onResult_(std::move(result));
    lock.lock();
}

void PipeBackend::submit(ConversionRequest request) {
    std::unique_lock lock(mutex_);
    outstanding_ = request;
    outstandingSent_ = false;
    outstandingDeadline_ = GetTickCount64() + kConnectGraceMs;
    if (connection_) {
        protocol::Message message;
        message.type = protocol::Type::Submit;
        message.request = std::move(request);
        if (send(message)) {
            outstandingSent_ = true;
        } else {
            connection_->close(); // the reader notices and reconnects
        }
    }
}

void PipeBackend::cancel() {
    std::lock_guard lock(mutex_);
    outstanding_.reset();
    protocol::Message message;
    message.type = protocol::Type::Cancel;
    send(message);
}

void PipeBackend::preload() {
    std::lock_guard lock(mutex_);
    protocol::Message message;
    message.type = protocol::Type::Preload;
    if (!send(message)) {
        preloadWanted_ = true; // sent once connected
    }
}

void PipeBackend::record(const std::string &reading, const std::string &text) {
    std::lock_guard lock(mutex_);
    protocol::Message message;
    message.type = protocol::Type::Record;
    message.reading = reading;
    message.text = text;
    sendOrKeep(std::move(message));
}

void PipeBackend::forget(const std::string &reading, const std::string &text) {
    std::lock_guard lock(mutex_);
    protocol::Message message;
    message.type = protocol::Type::Forget;
    message.reading = reading;
    message.text = text;
    sendOrKeep(std::move(message));
}

void PipeBackend::addWord(const std::string &reading, const std::string &text) {
    std::lock_guard lock(mutex_);
    protocol::Message message;
    message.type = protocol::Type::AddWord;
    message.reading = reading;
    message.text = text;
    sendOrKeep(std::move(message));
}

void PipeBackend::noteUsage(size_t characters, size_t conversions) {
    if (!usageEnabled_) {
        return;
    }
    std::lock_guard lock(mutex_);
    protocol::Message message;
    message.type = protocol::Type::Usage;
    message.characters = static_cast<uint32_t>(characters);
    message.conversions = static_cast<uint32_t>(conversions);
    send(message);
}

void PipeBackend::run() {
    const bool mayStartServer = !serverPath_.empty() && !inAppContainer();
    while (WaitForSingleObject(stopEvent_, 0) != WAIT_OBJECT_0) {
        HANDLE pipe = connectToServer(200);
        if (!pipe) {
            if (mayStartServer && GetTickCount64() - lastServerStart_ > 2000) {
                lastServerStart_ = GetTickCount64();
                STARTUPINFOW si{sizeof(si)};
                PROCESS_INFORMATION pi{};
                std::wstring commandLine = L"\"" + serverPath_ + L"\"";
                if (CreateProcessW(serverPath_.c_str(), commandLine.data(), nullptr, nullptr,
                                   FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr,
                                   &si, &pi)) {
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                }
            }
            std::unique_lock lock(mutex_);
            if (outstanding_ && GetTickCount64() > outstandingDeadline_) {
                failOutstanding(lock);
            }
            lock.unlock();
            WaitForSingleObject(stopEvent_, 100);
            continue;
        }

        auto connection = std::make_shared<PipeConnection>(pipe);
        {
            std::unique_lock lock(mutex_);
            connection_ = connection;
            if (preloadWanted_) {
                protocol::Message message;
                message.type = protocol::Type::Preload;
                send(message);
                preloadWanted_ = false;
            }
            while (!kept_.empty() && send(kept_.front())) {
                kept_.pop_front();
            }
            if (outstanding_ && !outstandingSent_) {
                protocol::Message message;
                message.type = protocol::Type::Submit;
                message.request = *outstanding_;
                outstandingSent_ = send(message);
            }
        }
        SetEvent(connectedEvent_);
        if (WaitForSingleObject(stopEvent_, 0) == WAIT_OBJECT_0) {
            connection->close(); // the destructor may have missed it
        }

        protocol::Message message;
        while (connection->receive(message)) {
            if (message.type != protocol::Type::Result) {
                continue;
            }
            std::unique_lock lock(mutex_);
            if (outstanding_ && outstanding_->id == message.result.id) {
                outstanding_.reset();
            }
            lock.unlock();
            onResult_(std::move(message.result));
        }

        // Disconnected (the server stopped, or we are shutting down): a
        // request in flight will never be answered.
        std::unique_lock lock(mutex_);
        connection_.reset();
        ResetEvent(connectedEvent_);
        if (outstanding_ && outstandingSent_) {
            failOutstanding(lock);
        }
    }
}

} // namespace aster::win
