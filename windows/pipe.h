#pragma once

#include "protocol.h"

#include <windows.h>

#include <mutex>
#include <string>

namespace aster::win {

// A connected named pipe (overlapped), carrying protocol frames. send() may be
// called from any thread while another thread blocks in receive().
class PipeConnection {
public:
    explicit PipeConnection(HANDLE pipe); // takes ownership
    ~PipeConnection();
    PipeConnection(const PipeConnection &) = delete;
    PipeConnection &operator=(const PipeConnection &) = delete;

    bool send(const protocol::Message &message);
    // Waits for the next message. Returns false when the pipe is closed or
    // broken, a malformed frame arrives, or close() was called.
    bool receive(protocol::Message &message);
    // Makes receive() return false; further sends fail.
    void close();

    HANDLE handle() const { return pipe_; }

private:
    HANDLE pipe_;
    HANDLE closeEvent_;
    HANDLE readEvent_;
    HANDLE writeEvent_;
    std::mutex writeMutex_;
    protocol::FrameReader reader_;
};

// Connects to this user's conversion server. Returns nullptr if it is not
// running (or not reachable within `timeoutMs`), or if the pipe is not owned
// by the current user (someone else squatting the name).
HANDLE connectToServer(DWORD timeoutMs);

// Creates a server end of the pipe that only this user (and their sandboxed
// AppContainer apps) can open. `first`: fail if the pipe already exists.
HANDLE createServerPipe(bool first);

} // namespace aster::win
