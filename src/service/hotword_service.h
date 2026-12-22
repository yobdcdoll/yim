#pragma once

#include <windows.h>

#include <memory>
#include <mutex>
#include <string>

#include "common/json.h"
#include "service/hotword_source.h"

namespace yim {

struct HotwordServiceConfig {
    std::wstring dataDir;
    std::wstring sourceFile;  // optional explicit local feed
    std::wstring sourceUrl;   // optional explicit HTTP(S) feed
    DWORD pollIntervalSec = 300;
};

struct HotwordUpdateResult {
    bool ok = false;
    bool updated = false;
    int version = 0;
    int previousVersion = 0;
    std::string updatedAt;
    std::string message;
};

// Runs in yim_service.exe. Owns all hotword fetching/validation/atomic file writes
// and answers IPC requests from the TIP (refresh/status/ping) and from the CLI.
class HotwordService {
public:
    static constexpr const wchar_t* kServiceName = L"yim_service";
    static constexpr const wchar_t* kServiceVersion = L"0.1.0";

    explicit HotwordService(HotwordServiceConfig config);
    ~HotwordService();

    // Loads the current snapshot state and selects the configured feed source.
    bool Init(std::string* error = nullptr);

    // Fetches from the source, validates, and atomically replaces hotwords.json when newer.
    // Serialized internally; safe to call from the pipe thread and the poll loop.
    HotwordUpdateResult RefreshNow(bool manual);

    // Handles one newline-delimited JSON request; returns single-line JSON (no newline).
    std::string HandleIpc(const std::string& requestJson);

    JsonValue StatusObject() const;
    std::string StatusJson() const;

    void RequestStop();
    HANDLE StopEvent() const { return stopEvent_; }
    DWORD PollIntervalMs() const;
    const HotwordServiceConfig& config() const { return config_; }

private:
    JsonValue StatusObjectLocked() const;
    void PersistStateLocked() const;
    std::wstring HotwordsPath() const;
    std::wstring StatePath() const;

    HotwordServiceConfig config_;
    std::unique_ptr<IHotwordSource> source_;
    std::wstring sourceDescription_;
    HANDLE stopEvent_ = nullptr;

    mutable std::mutex stateMutex_;
    std::mutex refreshMutex_;

    // Protected by stateMutex_.
    int hotwordVersion_ = 0;
    std::string hotwordUpdatedAt_;
    bool hotwordFileValid_ = false;
    std::string lastCheck_ = "never";
    std::string lastResult_ = "never";
    std::string lastError_;
    unsigned long long refreshCount_ = 0;
    unsigned long long updateCount_ = 0;
};

}  // namespace yim
