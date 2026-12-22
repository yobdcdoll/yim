// Newline-delimited JSON over a per-user named pipe.
//
// Boundary rule: this is the ONLY channel between the TSF DLL and the network-facing
// background service (yim_service.exe). The TIP process never opens sockets/HTTP.
#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace yim {

constexpr wchar_t kYimPipeName[] = L"\\\\.\\pipe\\yim_service_v1";
constexpr DWORD kIpcDefaultTimeoutMs = 500;

// Performs one request/response round trip. Returns the response JSON line without
// the trailing newline, or an empty string on failure (error populated if provided).
std::string IpcRequest(const std::string& requestJson, DWORD timeoutMs = kIpcDefaultTimeoutMs,
                       std::string* error = nullptr);

// Single-line JSON request builder: e.g. BuildIpcRequest("status") ->
// {"cmd":"status"}.
std::string BuildIpcRequest(const std::string& cmd);

// Minimal, blocking, single-client-at-a-time pipe server. The handler receives the
// request line and returns a single-line JSON response (without newline).
class PipeServer {
public:
    using Handler = std::function<std::string(const std::string& requestJson)>;

    explicit PipeServer(Handler handler);
    ~PipeServer();

    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    bool Start(std::string* error = nullptr);
    void Stop();
    bool IsRunning() const { return running_.load(); }

private:
    void ThreadMain();
    Handler handler_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> running_{false};
    std::thread thread_;
};

}  // namespace yim
