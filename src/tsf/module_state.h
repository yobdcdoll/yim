// Process-wide module state shared by the TIP, class factory and DLL entry points.
#pragma once

#include <windows.h>

#include <atomic>

namespace yim {

// Live COM objects (TextService instances) plus IClassFactory::LockServer locks.
extern std::atomic<LONG> g_comObjectCount;
// Detached worker threads (used only for fire-and-forget IPC refresh requests).
extern std::atomic<LONG> g_asyncWorkers;

bool CanUnloadNow();

// Sends a non-blocking "refresh" request to yim_service.exe over the named pipe.
// The worker thread never touches the TextService instance, so unloading is safe.
void FireHotwordRefreshAsync();

// Optional diagnostics toggled by env var YIM_VERBOSE_LOG=1 (checked once at load).
bool VerboseLogEnabled();
void SetVerboseLogEnabled(bool enabled);

}  // namespace yim
