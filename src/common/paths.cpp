#include "paths.h"

#include "utf.h"

#include <cstdio>
#include <vector>

namespace yim {

std::wstring GetEnvVar(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring value(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    value.resize(written);
    return value;
}

std::wstring GetYimRootDir() {
    std::wstring home = GetEnvVar(L"YIM_HOME");
    if (!home.empty()) return home;
    std::wstring local = GetEnvVar(L"LOCALAPPDATA");
    if (local.empty()) local = L".";
    return JoinPath(local, L"YIM");
}

std::wstring GetYimDataDir() {
    std::wstring data = GetEnvVar(L"YIM_DATA_DIR");
    if (!data.empty()) return data;
    return JoinPath(GetYimRootDir(), L"data");
}

std::wstring GetYimLogDir() {
    std::wstring logs = GetEnvVar(L"YIM_LOG_DIR");
    if (!logs.empty()) return logs;
    return JoinPath(GetYimRootDir(), L"logs");
}

std::wstring GetModuleDir(HMODULE module) {
    std::vector<wchar_t> buffer(512);
    for (;;) {
        DWORD n = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (n == 0) return L".";
        if (n < buffer.size() - 1) break;
        buffer.resize(buffer.size() * 2);
    }
    return ParentDir(std::wstring(buffer.data(), wcslen(buffer.data())));
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& leaf) {
    if (dir.empty()) return leaf;
    if (leaf.empty()) return dir;
    wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') return dir + leaf;
    return dir + L"\\" + leaf;
}

std::wstring FileNameOf(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

std::wstring ParentDir(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L".";
    if (pos == 0) return path.substr(0, 1);
    return path.substr(0, pos);
}

bool EnsureDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) return true;
    // Create parents recursively.
    std::wstring parent = ParentDir(path);
    if (parent != path && !parent.empty() && parent != L".") {
        EnsureDirectory(parent);
    }
    return CreateDirectoryW(path.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool FileExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

FileStamp GetFileStamp(const std::wstring& path) {
    FileStamp stamp;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return stamp;
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return stamp;
    stamp.exists = true;
    stamp.size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    stamp.mtime = (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
    return stamp;
}

bool ReadFileBytes(const std::wstring& path, std::string* out) {
    if (!out) return false;
    out->clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > 32 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out->resize(static_cast<size_t>(size.QuadPart));
    size_t total = 0;
    while (total < out->size()) {
        DWORD chunk = 0;
        DWORD want = static_cast<DWORD>((out->size() - total) > 0x100000 ? 0x100000 : (out->size() - total));
        if (!ReadFile(h, out->data() + total, want, &chunk, nullptr) || chunk == 0) {
            CloseHandle(h);
            out->clear();
            return false;
        }
        total += chunk;
    }
    CloseHandle(h);
    return true;
}

bool ReadFileText(const std::wstring& path, std::wstring* out) {
    std::string bytes;
    if (!ReadFileBytes(path, &bytes)) return false;
    // Strip a UTF-8 BOM if present.
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }
    *out = Utf8ToWide(bytes);
    return true;
}

bool AtomicWriteFile(const std::wstring& path, const std::string& bytes) {
    std::wstring dir = ParentDir(path);
    if (!EnsureDirectory(dir)) return false;
    static volatile LONG counter = 0;
    wchar_t suffix[96];
    std::swprintf(suffix, 96, L".tmp.%lu.%ld.%lld", GetCurrentProcessId(), InterlockedIncrement(&counter),
                  static_cast<long long>(GetTickCount64()));
    std::wstring tmp = path + suffix;
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t total = 0;
    bool ok = true;
    while (total < bytes.size()) {
        DWORD chunk = 0;
        DWORD want = static_cast<DWORD>((bytes.size() - total) > 0x100000 ? 0x100000 : (bytes.size() - total));
        if (!WriteFile(h, bytes.data() + total, want, &chunk, nullptr) || chunk == 0) {
            ok = false;
            break;
        }
        total += chunk;
    }
    if (ok) ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool AtomicWriteFile(const std::wstring& path, const std::wstring& text) {
    std::string utf8 = WideToUtf8(text);
    // Write a UTF-8 BOM for human-editable JSON files so Notepad detects the encoding.
    std::string payload;
    payload.reserve(utf8.size() + 3);
    payload.append("\xEF\xBB\xBF", 3);
    payload.append(utf8);
    return AtomicWriteFile(path, payload);
}

uint64_t UnixTimeSeconds() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    // FILETIME epoch is 1601-01-01, Unix epoch offset is 11644473600 seconds.
    return (ui.QuadPart / 10000000ULL) - 11644473600ULL;
}

std::string Iso8601UtcNow() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02uZ", st.wYear, st.wMonth, st.wDay, st.wHour,
                  st.wMinute, st.wSecond);
    return buf;
}

std::wstring FormatWinError(HRESULT hr) {
    wchar_t buf[64];
    std::swprintf(buf, 64, L"0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

void AppendLog(const wchar_t* logFileName, const std::string& utf8Line) {
    std::wstring dir = GetYimLogDir();
    if (!EnsureDirectory(dir)) return;
    std::wstring path = JoinPath(dir, logFileName);
    FileStamp stamp = GetFileStamp(path);
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    if (stamp.exists && stamp.size > 1024 * 1024) {
        // Truncate oversized logs. Best-effort; failures are ignored.
        SetFilePointer(h, 0, nullptr, FILE_BEGIN);
        SetEndOfFile(h);
    }
    char ts[32];
    SYSTEMTIME st{};
    GetLocalTime(&st);
    int n = std::snprintf(ts, sizeof(ts), "%04u-%02u-%02u %02u:%02u:%02u.%03u ", st.wYear, st.wMonth, st.wDay,
                          st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::string line;
    line.reserve(static_cast<size_t>(n) + utf8Line.size() + 2);
    line.append(ts, static_cast<size_t>(n));
    line.append(utf8Line);
    line.append("\r\n");
    DWORD written = 0;
    WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(h);
}

}  // namespace yim
