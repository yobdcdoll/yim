#include "module_state.h"

#include <thread>

#include "common/ipc.h"
#include "common/paths.h"

namespace yim {

std::atomic<LONG> g_comObjectCount{0};
std::atomic<LONG> g_asyncWorkers{0};

namespace {
std::atomic<bool> g_refreshInFlight{false};
std::atomic<ULONGLONG> g_lastRefreshTick{0};
std::atomic<bool> g_verboseLog{false};
constexpr ULONGLONG kRefreshThrottleMs = 15000;
}  // namespace

bool CanUnloadNow() {
    return g_comObjectCount.load() == 0 && g_asyncWorkers.load() == 0;
}

bool VerboseLogEnabled() {
    return g_verboseLog.load();
}

void SetVerboseLogEnabled(bool enabled) {
    g_verboseLog.store(enabled);
}

void FireHotwordRefreshAsync() {
    ULONGLONG now = GetTickCount64();
    ULONGLONG last = g_lastRefreshTick.load();
    if (last != 0 && now - last < kRefreshThrottleMs) return;

    bool expected = false;
    if (!g_refreshInFlight.compare_exchange_strong(expected, true)) return;
    g_lastRefreshTick.store(now);
    g_asyncWorkers.fetch_add(1);

    // The thread only uses code and globals protected by g_asyncWorkers; it never
    // captures a TextService pointer. DllCanUnloadNow keeps the DLL loaded meanwhile.
    std::thread([]() {
        std::string error;
        IpcRequest(BuildIpcRequest("refresh"), 300, &error);
        g_refreshInFlight.store(false);
        g_asyncWorkers.fetch_sub(1);
    }).detach();
}

}  // namespace yim
