#include "hotword_source.h"

#include <winhttp.h>

#include <vector>

#include "common/paths.h"
#include "common/utf.h"

namespace yim {

FileHotwordSource::FileHotwordSource(std::wstring path, size_t maxBytes)
    : path_(std::move(path)), maxBytes_(maxBytes) {}

std::wstring FileHotwordSource::Describe() const {
    return L"file:" + path_;
}

HotwordFetchResult FileHotwordSource::Fetch() {
    HotwordFetchResult result;
    FileStamp stamp = GetFileStamp(path_);
    if (!stamp.exists) {
        result.error = "source file not found: " + WideToUtf8(path_);
        return result;
    }
    if (stamp.size > maxBytes_) {
        result.error = "source file too large";
        return result;
    }
    std::string bytes;
    if (!ReadFileBytes(path_, &bytes)) {
        result.error = "failed to read source file: " + WideToUtf8(path_);
        return result;
    }
    if (bytes.size() > maxBytes_) {
        result.error = "source file too large";
        return result;
    }
    result.ok = true;
    result.body = std::move(bytes);
    result.httpStatus = 0;
    return result;
}

HttpHotwordSource::HttpHotwordSource(std::wstring url, DWORD timeoutMs, size_t maxBytes)
    : url_(std::move(url)), timeoutMs_(timeoutMs), maxBytes_(maxBytes) {}

std::wstring HttpHotwordSource::Describe() const {
    return L"http:" + url_;
}

HotwordFetchResult HttpHotwordSource::Fetch() {
    HotwordFetchResult result;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url_.c_str(), static_cast<DWORD>(url_.size()), 0, &uc)) {
        result.error = "invalid feed URL";
        return result;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        result.error = "unsupported URL scheme (http/https only)";
        return result;
    }
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (path.empty()) path = L"/";

    HINTERNET session = WinHttpOpen(L"YIM-Service/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        session = WinHttpOpen(L"YIM-Service/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        result.error = "WinHttpOpen failed: " + std::to_string(GetLastError());
        return result;
    }
    WinHttpSetTimeouts(session, static_cast<int>(timeoutMs_), static_cast<int>(timeoutMs_),
                       static_cast<int>(timeoutMs_), static_cast<int>(timeoutMs_));

    HINTERNET connect = WinHttpConnect(session, host.c_str(), uc.nPort, 0);
    if (!connect) {
        result.error = "WinHttpConnect failed: " + std::to_string(GetLastError());
        WinHttpCloseHandle(session);
        return result;
    }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!request) {
        result.error = "WinHttpOpenRequest failed: " + std::to_string(GetLastError());
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        return result;
    }

    bool ok = false;
    const wchar_t* headers = L"Accept: application/json\r\n";
    if (!WinHttpSendRequest(request, headers, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        result.error = "WinHttpSendRequest failed: " + std::to_string(GetLastError());
    } else if (!WinHttpReceiveResponse(request, nullptr)) {
        result.error = "WinHttpReceiveResponse failed: " + std::to_string(GetLastError());
    } else {
        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
        result.httpStatus = status;
        if (status < 200 || status >= 300) {
            result.error = "HTTP status " + std::to_string(status);
        } else {
            ok = true;
            std::string body;
            for (;;) {
                DWORD available = 0;
                if (!WinHttpQueryDataAvailable(request, &available)) {
                    result.error = "WinHttpQueryDataAvailable failed: " + std::to_string(GetLastError());
                    ok = false;
                    break;
                }
                if (available == 0) break;
                if (body.size() + available > maxBytes_) {
                    result.error = "feed response too large";
                    ok = false;
                    break;
                }
                std::vector<char> chunk(available);
                DWORD read = 0;
                if (!WinHttpReadData(request, chunk.data(), available, &read)) {
                    result.error = "WinHttpReadData failed: " + std::to_string(GetLastError());
                    ok = false;
                    break;
                }
                if (read == 0) break;
                body.append(chunk.data(), read);
            }
            if (ok) result.body = std::move(body);
        }
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);

    if (ok && result.body.empty()) {
        result.error = "empty feed response";
        ok = false;
    }
    result.ok = ok;
    return result;
}

std::unique_ptr<IHotwordSource> CreateConfiguredSource(const std::wstring& explicitFile,
                                                       const std::wstring& explicitUrl) {
    std::wstring url = explicitUrl;
    if (url.empty()) url = GetEnvVar(L"YIM_HOTWORD_URL");
    std::wstring file = explicitFile;
    if (file.empty()) file = GetEnvVar(L"YIM_HOTWORD_SOURCE");

    if (!url.empty()) return std::make_unique<HttpHotwordSource>(url);
    if (!file.empty()) return std::make_unique<FileHotwordSource>(file);
    return nullptr;
}

}  // namespace yim
