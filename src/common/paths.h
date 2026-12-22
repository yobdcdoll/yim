#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace yim {

// Directory resolution
//   YIM_HOME       overrides the root directory (default: %LOCALAPPDATA%\YIM)
//   YIM_DATA_DIR   overrides the data directory (default: <root>\data)
//   YIM_LOG_DIR    overrides the log directory  (default: <root>\logs)
std::wstring GetEnvVar(const wchar_t* name);
std::wstring GetYimRootDir();
std::wstring GetYimDataDir();
std::wstring GetYimLogDir();
std::wstring GetModuleDir(HMODULE module);
std::wstring JoinPath(const std::wstring& dir, const std::wstring& leaf);
std::wstring FileNameOf(const std::wstring& path);
std::wstring ParentDir(const std::wstring& path);

// File helpers
bool EnsureDirectory(const std::wstring& path);
bool FileExists(const std::wstring& path);

struct FileStamp {
    bool exists = false;
    uint64_t size = 0;
    uint64_t mtime = 0;  // FILETIME as 64-bit value

    bool operator==(const FileStamp& other) const {
        return exists == other.exists && size == other.size && mtime == other.mtime;
    }
    bool operator!=(const FileStamp& other) const { return !(*this == other); }
};

FileStamp GetFileStamp(const std::wstring& path);
bool ReadFileBytes(const std::wstring& path, std::string* out);
bool ReadFileText(const std::wstring& path, std::wstring* out);
// Writes to a sibling temp file, flushes it, then atomically replaces the target.
bool AtomicWriteFile(const std::wstring& path, const std::string& utf8Bytes);
bool AtomicWriteFile(const std::wstring& path, const std::wstring& text);

// Time helpers
uint64_t UnixTimeSeconds();
std::string Iso8601UtcNow();

std::wstring FormatWinError(HRESULT hr);

// Small append-only diagnostic log. The file is truncated when it exceeds 1 MiB.
void AppendLog(const wchar_t* logFileName, const std::string& utf8Line);

}  // namespace yim
