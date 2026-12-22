#include "ipc.h"

#include <algorithm>

namespace yim {

namespace {

constexpr DWORD kPipeBufferSize = 64 * 1024;
constexpr size_t kMaxLineBytes = 64 * 1024;

bool WriteAll(HANDLE pipe, const std::string& data) {
    size_t total = 0;
    while (total < data.size()) {
        DWORD written = 0;
        if (!WriteFile(pipe, data.data() + total, static_cast<DWORD>(data.size() - total), &written, nullptr) ||
            written == 0) {
            return false;
        }
        total += written;
    }
    return true;
}

bool ReadLine(HANDLE pipe, std::string* out) {
    out->clear();
    char ch = 0;
    while (out->size() < kMaxLineBytes) {
        DWORD got = 0;
        if (!ReadFile(pipe, &ch, 1, &got, nullptr) || got == 0) return false;
        if (ch == '\n') return true;
        if (ch != '\r') out->push_back(ch);
    }
    return false;
}

std::string SanitizeSingleLine(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '\r' || c == '\n') continue;
        out.push_back(c);
    }
    return out;
}

}  // namespace

std::string BuildIpcRequest(const std::string& cmd) {
    // Commands are fixed identifiers; escape defensively anyway.
    std::string escaped;
    for (char c : cmd) {
        if (c == '"' || c == '\\') escaped.push_back('\\');
        escaped.push_back(c);
    }
    return std::string("{\"cmd\":\"") + escaped + "\"}";
}

std::string IpcRequest(const std::string& requestJson, DWORD timeoutMs, std::string* error) {
    if (error) error->clear();
    std::string request = SanitizeSingleLine(requestJson);
    if (request.empty()) request = "{}";
    request.push_back('\n');

    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    HANDLE pipe = INVALID_HANDLE_VALUE;
    DWORD lastError = 0;

    // Connect with retry: the server may briefly be between pipe instances.
    for (;;) {
        pipe = CreateFileW(kYimPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) break;
        lastError = GetLastError();
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            if (error) *error = "connect failed, win32 error " + std::to_string(lastError);
            return {};
        }
        DWORD remaining = static_cast<DWORD>(deadline - now);
        if (lastError == ERROR_PIPE_BUSY) {
            WaitNamedPipeW(kYimPipeName, std::min<DWORD>(remaining, 50));
        } else {
            Sleep(std::min<DWORD>(remaining, 10));
        }
    }

    bool ok = WriteAll(pipe, request);
    std::string response;
    if (ok) {
        char buf[1024];
        bool sawNewline = false;
        for (;;) {
            DWORD available = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
                if (GetTickCount64() >= deadline) {
                    if (error) *error = "timed out waiting for response";
                } else if (error) {
                    *error = "pipe closed before response";
                }
                ok = false;
                break;
            }
            if (available == 0) {
                if (GetTickCount64() >= deadline) {
                    if (error) *error = "timed out waiting for response";
                    ok = false;
                    break;
                }
                Sleep(2);
                continue;
            }
            DWORD got = 0;
            DWORD want = std::min<DWORD>(available, static_cast<DWORD>(sizeof(buf)));
            if (!ReadFile(pipe, buf, want, &got, nullptr) || got == 0) {
                if (error) *error = "read failed";
                ok = false;
                break;
            }
            response.append(buf, got);
            if (response.find('\n') != std::string::npos) {
                sawNewline = true;
                break;
            }
            if (response.size() > kMaxLineBytes) {
                if (error) *error = "response too large";
                ok = false;
                break;
            }
        }
        if (ok && !sawNewline) {
            // The server closed the connection after writing; accept a complete line if any.
            if (response.empty() && error) *error = "empty response";
            ok = !response.empty();
        }
    } else if (error) {
        *error = "write failed, win32 error " + std::to_string(GetLastError());
    }
    CloseHandle(pipe);

    if (!ok) return {};
    response = SanitizeSingleLine(response);
    return response;
}

PipeServer::PipeServer(Handler handler) : handler_(std::move(handler)) {}

PipeServer::~PipeServer() {
    Stop();
}

bool PipeServer::Start(std::string* error) {
    if (running_.load()) return true;
    stop_.store(false);
    running_.store(true);
    thread_ = std::thread(&PipeServer::ThreadMain, this);
    if (error) error->clear();
    return true;
}

void PipeServer::Stop() {
    if (!thread_.joinable()) {
        running_.store(false);
        return;
    }
    stop_.store(true);
    // Wake a blocked ConnectNamedPipe (if any) with a throwaway connection.
    HANDLE h = CreateFileW(kYimPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        const char wake[] = "{\"cmd\":\"__wake\"}\n";
        DWORD written = 0;
        WriteFile(h, wake, static_cast<DWORD>(sizeof(wake) - 1), &written, nullptr);
        CloseHandle(h);
    }
    if (thread_.joinable()) thread_.join();
    running_.store(false);
}

void PipeServer::ThreadMain() {
    while (!stop_.load()) {
        HANDLE pipe = CreateNamedPipeW(kYimPipeName, PIPE_ACCESS_DUPLEX,
                                       PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                       1, kPipeBufferSize, kPipeBufferSize, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            if (!stop_.load()) Sleep(50);
            continue;
        }
        BOOL connected = ConnectNamedPipe(pipe, nullptr);
        if (!connected && GetLastError() != ERROR_PIPE_CONNECTED) {
            CloseHandle(pipe);
            if (!stop_.load()) Sleep(20);
            continue;
        }
        if (stop_.load()) {
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
            break;
        }
        std::string request;
        if (ReadLine(pipe, &request) && handler_) {
            std::string response = SanitizeSingleLine(handler_(request));
            if (response.empty()) response = "{\"ok\":false,\"error\":\"empty handler response\"}";
            response.push_back('\n');
            WriteAll(pipe, response);
            FlushFileBuffers(pipe);
        }
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }
    running_.store(false);
}

}  // namespace yim
