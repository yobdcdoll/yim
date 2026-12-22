// Hotword feeds. Networking lives ONLY in yim_service.exe (never in the TIP DLL).
#pragma once

#include <windows.h>

#include <memory>
#include <string>

namespace yim {

struct HotwordFetchResult {
    bool ok = false;
    std::string body;
    std::string error;
    DWORD httpStatus = 0;
};

class IHotwordSource {
public:
    virtual ~IHotwordSource() = default;
    virtual std::wstring Describe() const = 0;
    virtual HotwordFetchResult Fetch() = 0;
};

// Reads a hotwords JSON document from a local file (offline feed / manual updates).
class FileHotwordSource : public IHotwordSource {
public:
    explicit FileHotwordSource(std::wstring path, size_t maxBytes = 4 * 1024 * 1024);
    std::wstring Describe() const override;
    HotwordFetchResult Fetch() override;

private:
    std::wstring path_;
    size_t maxBytes_;
};

// Fetches a hotwords JSON document over HTTP(S) with WinHTTP.
class HttpHotwordSource : public IHotwordSource {
public:
    HttpHotwordSource(std::wstring url, DWORD timeoutMs = 5000, size_t maxBytes = 4 * 1024 * 1024);
    std::wstring Describe() const override;
    HotwordFetchResult Fetch() override;

private:
    std::wstring url_;
    DWORD timeoutMs_;
    size_t maxBytes_;
};

// Chooses a source from explicit config first, then environment variables:
//   YIM_HOTWORD_URL     HTTP(S) feed URL
//   YIM_HOTWORD_SOURCE  path to a local JSON feed
// Returns nullptr if neither is configured.
std::unique_ptr<IHotwordSource> CreateConfiguredSource(const std::wstring& explicitFile,
                                                       const std::wstring& explicitUrl);

}  // namespace yim
