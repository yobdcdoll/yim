#include "hotword_service.h"

#include <cstdio>

#include "common/paths.h"
#include "common/utf.h"
#include "core/lexicon.h"

namespace yim {

HotwordService::HotwordService(HotwordServiceConfig config) : config_(std::move(config)) {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

HotwordService::~HotwordService() {
    if (stopEvent_) CloseHandle(stopEvent_);
}

std::wstring HotwordService::HotwordsPath() const {
    return JoinPath(config_.dataDir, L"hotwords.json");
}

std::wstring HotwordService::StatePath() const {
    return JoinPath(config_.dataDir, L"service.state.json");
}

DWORD HotwordService::PollIntervalMs() const {
    DWORD sec = config_.pollIntervalSec;
    if (sec < 1) sec = 1;
    if (sec > 86400) sec = 86400;
    return sec * 1000;
}

void HotwordService::RequestStop() {
    if (stopEvent_) SetEvent(stopEvent_);
}

bool HotwordService::Init(std::string* error) {
    if (error) error->clear();
    if (!EnsureDirectory(config_.dataDir)) {
        if (error) *error = "cannot create data directory: " + WideToUtf8(config_.dataDir);
        return false;
    }

    // Explicit config > environment > bundled seed next to the data files.
    std::unique_ptr<IHotwordSource> selected = CreateConfiguredSource(config_.sourceFile, config_.sourceUrl);
    if (!selected) {
        std::wstring seed = JoinPath(config_.dataDir, L"hotwords.seed.json");
        if (FileExists(seed)) {
            selected = std::make_unique<FileHotwordSource>(seed);
        }
    }
    source_ = std::move(selected);
    sourceDescription_ = source_ ? source_->Describe() : L"(none configured)";

    // Inspect the existing snapshot so we know the current version.
    int version = 0;
    std::string updatedAt;
    bool valid = false;
    std::string bytes;
    if (FileExists(HotwordsPath()) && ReadFileBytes(HotwordsPath(), &bytes)) {
        HotwordsValidation info;
        std::string err;
        if (LexiconStore::ValidateHotwordsText(bytes, &info, &err)) {
            version = info.version;
            updatedAt = info.updatedAt;
            valid = true;
        } else {
            AppendLog(L"service.log", "existing hotwords.json is invalid and will be replaced on next refresh: " + err);
        }
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        hotwordVersion_ = version;
        hotwordUpdatedAt_ = updatedAt;
        hotwordFileValid_ = valid;
    }
    PersistStateLocked();
    return true;
}

HotwordUpdateResult HotwordService::RefreshNow(bool manual) {
    std::lock_guard<std::mutex> refreshLock(refreshMutex_);
    HotwordUpdateResult result;
    if (!source_) {
        result.message = "no hotword source configured (set --source-file, --source-url, YIM_HOTWORD_SOURCE or YIM_HOTWORD_URL)";
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            lastCheck_ = Iso8601UtcNow();
            lastResult_ = "error";
            lastError_ = result.message;
            ++refreshCount_;
        }
        PersistStateLocked();
        AppendLog(L"service.log", "refresh skipped: " + result.message);
        return result;
    }

    HotwordFetchResult fetched = source_->Fetch();
    const std::string now = Iso8601UtcNow();

    auto recordFailure = [&](const std::string& message) {
        result.ok = false;
        result.message = message;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            lastCheck_ = now;
            lastResult_ = "error";
            lastError_ = message;
            result.previousVersion = hotwordVersion_;
            result.version = hotwordVersion_;
            ++refreshCount_;
        }
        PersistStateLocked();
        AppendLog(L"service.log", "refresh failed (" + WideToUtf8(sourceDescription_) + "): " + message);
    };

    if (!fetched.ok) {
        recordFailure("fetch failed: " + fetched.error);
        return result;
    }

    HotwordsValidation info;
    std::string validationError;
    if (!LexiconStore::ValidateHotwordsText(fetched.body, &info, &validationError)) {
        recordFailure("feed validation failed: " + validationError);
        return result;
    }

    bool replace = false;
    int previousVersion = 0;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        previousVersion = hotwordVersion_;
        replace = !hotwordFileValid_ || info.version > hotwordVersion_ ||
                  (manual && info.version == hotwordVersion_ && info.updatedAt != hotwordUpdatedAt_);
    }

    if (replace) {
        if (!AtomicWriteFile(HotwordsPath(), fetched.body)) {
            recordFailure("failed to write " + WideToUtf8(HotwordsPath()));
            return result;
        }
        std::lock_guard<std::mutex> lock(stateMutex_);
        hotwordVersion_ = info.version;
        hotwordUpdatedAt_ = info.updatedAt;
        hotwordFileValid_ = true;
        lastCheck_ = now;
        lastResult_ = "updated";
        lastError_.clear();
        ++refreshCount_;
        ++updateCount_;
    } else {
        std::lock_guard<std::mutex> lock(stateMutex_);
        lastCheck_ = now;
        lastResult_ = "unchanged";
        lastError_.clear();
        ++refreshCount_;
    }
    PersistStateLocked();

    result.ok = true;
    result.updated = replace;
    result.previousVersion = previousVersion;
    result.version = info.version;
    result.updatedAt = info.updatedAt;
    if (replace) {
        result.message = "hotwords updated from v" + std::to_string(previousVersion) + " to v" + std::to_string(info.version) +
                         " (" + std::to_string(info.entryCount) + " entries)";
    } else if (info.version < previousVersion) {
        result.message = "feed v" + std::to_string(info.version) + " is older than local v" + std::to_string(previousVersion) +
                         "; keeping local snapshot";
    } else {
        result.message = "hotwords already up to date (v" + std::to_string(previousVersion) + ")";
    }
    AppendLog(L"service.log", "refresh ok: " + result.message + " source=" + WideToUtf8(sourceDescription_));
    return result;
}

JsonValue HotwordService::StatusObjectLocked() const {
    JsonValue obj = JsonValue::MakeObject();
    obj["ok"] = JsonValue(true);
    obj["service"] = JsonValue("yim_service");
    obj["service_version"] = JsonValue("0.1.0");
    obj["pid"] = JsonValue(static_cast<double>(GetCurrentProcessId()));
    obj["data_dir"] = JsonValue(WideToUtf8(config_.dataDir));
    obj["source"] = JsonValue(WideToUtf8(sourceDescription_));
    obj["poll_interval_sec"] = JsonValue(static_cast<double>(PollIntervalMs() / 1000));
    obj["hotword_version"] = JsonValue(static_cast<double>(hotwordVersion_));
    obj["hotword_updated_at"] = JsonValue(hotwordUpdatedAt_);
    obj["hotword_file_valid"] = JsonValue(hotwordFileValid_);
    obj["last_check"] = JsonValue(lastCheck_);
    obj["last_result"] = JsonValue(lastResult_);
    obj["last_error"] = JsonValue(lastError_);
    obj["refresh_count"] = JsonValue(static_cast<double>(refreshCount_));
    obj["update_count"] = JsonValue(static_cast<double>(updateCount_));
    return obj;
}

JsonValue HotwordService::StatusObject() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return StatusObjectLocked();
}

std::string HotwordService::StatusJson() const {
    return StatusObject().Dump(0);
}

void HotwordService::PersistStateLocked() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    JsonValue state = StatusObjectLocked();
    state["schema"] = JsonValue(1.0);
    state["state_updated_at"] = JsonValue(Iso8601UtcNow());
    std::string text = state.Dump(2);
    text.push_back('\n');
    AtomicWriteFile(StatePath(), text);
}

std::string HotwordService::HandleIpc(const std::string& requestJson) {
    JsonValue request;
    std::string parseError;
    if (!JsonValue::Parse(requestJson, &request, &parseError) || !request.IsObject()) {
        JsonValue response = JsonValue::MakeObject();
        response["ok"] = JsonValue(false);
        response["error"] = JsonValue("invalid request JSON: " + parseError);
        return response.Dump(0);
    }
    const std::string cmd = JsonString(request, "cmd");
    if (cmd == "ping") {
        JsonValue response = JsonValue::MakeObject();
        response["ok"] = JsonValue(true);
        response["service"] = JsonValue("yim_service");
        response["service_version"] = JsonValue("0.1.0");
        response["pid"] = JsonValue(static_cast<double>(GetCurrentProcessId()));
        return response.Dump(0);
    }
    if (cmd == "status") {
        return StatusJson();
    }
    if (cmd == "refresh") {
        HotwordUpdateResult result = RefreshNow(true);
        JsonValue response = StatusObject();
        response["ok"] = JsonValue(result.ok);
        response["refresh_ok"] = JsonValue(result.ok);
        response["updated"] = JsonValue(result.updated);
        response["previous_version"] = JsonValue(static_cast<double>(result.previousVersion));
        response["version"] = JsonValue(static_cast<double>(result.version));
        response["message"] = JsonValue(result.message);
        return response.Dump(0);
    }
    if (cmd == "shutdown" || cmd == "stop") {
        RequestStop();
        JsonValue response = JsonValue::MakeObject();
        response["ok"] = JsonValue(true);
        response["service"] = JsonValue("yim_service");
        response["message"] = JsonValue("shutting down");
        return response.Dump(0);
    }
    if (cmd == "__wake" || cmd == "__noop") {
        return "{\"ok\":true}";
    }
    JsonValue response = JsonValue::MakeObject();
    response["ok"] = JsonValue(false);
    response["error"] = JsonValue("unknown command: " + cmd);
    return response.Dump(0);
}

}  // namespace yim
