// yim_service.exe — YIM's per-user background service.
//
// Responsibilities (deliberately kept OUT of the TSF DLL):
//   * fetch hotword feeds (local file feed or HTTP(S) via WinHTTP)
//   * validate and atomically publish data\hotwords.json
//   * serve the named-pipe IPC endpoint used by the TIP and by this CLI
//
// Usage:
//   yim_service.exe [run] [--data-dir DIR] [--source-file PATH | --source-url URL] [--interval SEC]
//   yim_service.exe once    [...]          one refresh, print status JSON
//   yim_service.exe status | ping | refresh | shutdown
//   yim_service.exe install-autostart | uninstall-autostart
//   yim_service.exe --version | --help
#include <windows.h>

#include <cstdio>
#include <string>

#include "common/ipc.h"
#include "common/json.h"
#include "common/paths.h"
#include "common/utf.h"
#include "service/hotword_service.h"

using namespace yim;

namespace {

HotwordService* g_service = nullptr;

BOOL WINAPI ConsoleCtrlHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT || type == CTRL_SHUTDOWN_EVENT) {
        if (g_service) g_service->RequestStop();
        return TRUE;
    }
    return FALSE;
}

void PrintUtf8(const std::string& text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

void PrintUsage() {
    PrintUtf8(
        "YIM background service 0.1.0\n"
        "\n"
        "Commands:\n"
        "  run (default)          Run the pipe server and periodic hotword updater\n"
        "  once                   Refresh hotwords once, print status JSON, exit\n"
        "  status                 Query the running service over IPC\n"
        "  ping                   Check whether the service is running\n"
        "  refresh                Ask the running service to refresh hotwords now\n"
        "  shutdown               Ask the running service to stop\n"
        "  install-autostart      Add HKCU Run entry for the current user\n"
        "  uninstall-autostart    Remove the HKCU Run entry\n"
        "  --version, --help\n"
        "\n"
        "Options:\n"
        "  --data-dir DIR         Override data directory (default: %LOCALAPPDATA%\\YIM\\data)\n"
        "  --source-file PATH     Local JSON hotword feed\n"
        "  --source-url URL       HTTP(S) hotword feed\n"
        "  --interval SEC         Poll interval in seconds (default 300)\n"
        "\n"
        "Environment: YIM_DATA_DIR, YIM_HOTWORD_SOURCE, YIM_HOTWORD_URL, YIM_POLL_INTERVAL\n"
        "Pipe: \\\\.\\pipe\\yim_service_v1 (newline-delimited JSON)\n");
}

struct Options {
    std::wstring command;
    std::wstring dataDir;
    std::wstring sourceFile;
    std::wstring sourceUrl;
    DWORD intervalSec = 0;
    bool help = false;
    bool version = false;
};

bool ParseOptions(int argc, wchar_t** argv, Options* out, std::wstring* error) {
    auto needValue = [&](int& i, const std::wstring& arg, std::wstring* value) -> bool {
        size_t eq = arg.find(L'=');
        if (eq != std::wstring::npos) {
            *value = arg.substr(eq + 1);
            return true;
        }
        if (i + 1 >= argc) {
            *error = L"missing value for " + arg;
            return false;
        }
        *value = argv[++i];
        return true;
    };

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        std::wstring name = arg;
        size_t eq = name.find(L'=');
        if (eq != std::wstring::npos) name = name.substr(0, eq);
        if (name == L"--help" || name == L"-h" || name == L"/?") {
            out->help = true;
        } else if (name == L"--version" || name == L"-v") {
            out->version = true;
        } else if (name == L"--data-dir") {
            if (!needValue(i, arg, &out->dataDir)) return false;
        } else if (name == L"--source-file") {
            if (!needValue(i, arg, &out->sourceFile)) return false;
        } else if (name == L"--source-url") {
            if (!needValue(i, arg, &out->sourceUrl)) return false;
        } else if (name == L"--interval") {
            std::wstring value;
            if (!needValue(i, arg, &value)) return false;
            wchar_t* end = nullptr;
            unsigned long sec = wcstoul(value.c_str(), &end, 10);
            if (!end || *end != L'\0' || sec == 0) {
                *error = L"invalid --interval value";
                return false;
            }
            out->intervalSec = static_cast<DWORD>(sec);
        } else if (!arg.empty() && arg[0] == L'-') {
            *error = L"unknown option: " + arg;
            return false;
        } else if (out->command.empty()) {
            out->command = arg;
        } else {
            *error = L"unexpected argument: " + arg;
            return false;
        }
    }
    if (out->command.empty()) out->command = L"run";
    return true;
}

bool ResponseOk(const std::string& responseJson) {
    JsonValue doc;
    if (!JsonValue::Parse(responseJson, &doc)) return false;
    return JsonBool(doc, "ok", false);
}

int DoIpcCommand(const std::string& cmd, DWORD timeoutMs) {
    std::string error;
    std::string response = IpcRequest(BuildIpcRequest(cmd), timeoutMs, &error);
    if (response.empty()) {
        PrintUtf8(std::string("{\"ok\":false,\"error\":\"service unavailable: ") + error + "\"}");
        return 1;
    }
    PrintUtf8(response);
    return ResponseOk(response) ? 0 : 1;
}

bool SetAutostart(bool enable, std::wstring* error) {
    const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    const wchar_t* kValueName = L"YIMService";
    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) {
        *error = L"RegCreateKeyEx failed: " + FormatWinError(HRESULT_FROM_WIN32(rc));
        return false;
    }
    bool ok = true;
    if (enable) {
        wchar_t exePath[MAX_PATH];
        DWORD n = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            RegCloseKey(key);
            *error = L"GetModuleFileName failed";
            return false;
        }
        std::wstring command = L"\"" + std::wstring(exePath, n) + L"\" run";
        DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(key, kValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()), bytes);
        if (rc != ERROR_SUCCESS) {
            ok = false;
            *error = L"RegSetValueEx failed: " + FormatWinError(HRESULT_FROM_WIN32(rc));
        }
    } else {
        rc = RegDeleteValueW(key, kValueName);
        if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) {
            ok = false;
            *error = L"RegDeleteValue failed: " + FormatWinError(HRESULT_FROM_WIN32(rc));
        }
    }
    RegCloseKey(key);
    return ok;
}

int RunDaemon(const Options& opts) {
    HotwordServiceConfig config;
    config.dataDir = opts.dataDir.empty() ? GetYimDataDir() : opts.dataDir;
    config.sourceFile = opts.sourceFile;
    config.sourceUrl = opts.sourceUrl;
    config.pollIntervalSec = opts.intervalSec != 0 ? opts.intervalSec : 300;
    if (opts.intervalSec == 0) {
        std::wstring envInterval = GetEnvVar(L"YIM_POLL_INTERVAL");
        if (!envInterval.empty()) {
            unsigned long sec = wcstoul(envInterval.c_str(), nullptr, 10);
            if (sec > 0) config.pollIntervalSec = static_cast<DWORD>(sec);
        }
    }

    HotwordService service(config);
    g_service = &service;
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    std::string error;
    if (!service.Init(&error)) {
        PrintUtf8(std::string("{\"ok\":false,\"error\":\"") + error + "\"}");
        return 2;
    }

    AppendLog(L"service.log", "starting yim_service " + WideToUtf8(std::wstring(HotwordService::kServiceVersion)) +
                                  " data_dir=" + WideToUtf8(config.dataDir));

    // Initial refresh so the snapshot is current as soon as the service starts.
    service.RefreshNow(false);

    PipeServer server([&service](const std::string& request) { return service.HandleIpc(request); });
    std::string startError;
    server.Start(&startError);

    JsonValue info = service.StatusObject();
    info["event"] = JsonValue("started");
    PrintUtf8(info.Dump(0));
    AppendLog(L"service.log", "pipe server listening on \\\\.\\pipe\\yim_service_v1");

    for (;;) {
        DWORD wait = WaitForSingleObject(service.StopEvent(), service.PollIntervalMs());
        if (wait == WAIT_OBJECT_0) break;
        service.RefreshNow(false);
        if (WaitForSingleObject(service.StopEvent(), 0) == WAIT_OBJECT_0) break;
    }

    server.Stop();
    g_service = nullptr;
    AppendLog(L"service.log", "yim_service stopped");
    JsonValue stopped = JsonValue::MakeObject();
    stopped["ok"] = JsonValue(true);
    stopped["event"] = JsonValue("stopped");
    PrintUtf8(stopped.Dump(0));
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    Options opts;
    std::wstring parseError;
    if (!ParseOptions(argc, argv, &opts, &parseError)) {
        PrintUtf8("{\"ok\":false,\"error\":\"" + WideToUtf8(parseError) + "\"}");
        PrintUsage();
        return 2;
    }
    if (opts.help) {
        PrintUsage();
        return 0;
    }
    if (opts.version) {
        PrintUtf8("yim_service 0.1.0");
        return 0;
    }

    const std::wstring& cmd = opts.command;
    if (cmd == L"run") return RunDaemon(opts);

    if (cmd == L"once") {
        HotwordServiceConfig config;
        config.dataDir = opts.dataDir.empty() ? GetYimDataDir() : opts.dataDir;
        config.sourceFile = opts.sourceFile;
        config.sourceUrl = opts.sourceUrl;
        config.pollIntervalSec = opts.intervalSec != 0 ? opts.intervalSec : 300;
        HotwordService service(config);
        std::string error;
        if (!service.Init(&error)) {
            PrintUtf8(std::string("{\"ok\":false,\"error\":\"") + error + "\"}");
            return 2;
        }
        HotwordUpdateResult result = service.RefreshNow(true);
        JsonValue status = service.StatusObject();
        status["ok"] = JsonValue(result.ok);
        status["updated"] = JsonValue(result.updated);
        status["message"] = JsonValue(result.message);
        PrintUtf8(status.Dump(0));
        return result.ok ? 0 : 2;
    }

    if (cmd == L"status") return DoIpcCommand("status", 1500);
    if (cmd == L"ping") return DoIpcCommand("ping", 1000);
    if (cmd == L"refresh") return DoIpcCommand("refresh", 12000);
    if (cmd == L"shutdown" || cmd == L"stop") return DoIpcCommand("shutdown", 1500);

    if (cmd == L"install-autostart" || cmd == L"uninstall-autostart") {
        std::wstring err;
        bool ok = SetAutostart(cmd == L"install-autostart", &err);
        PrintUtf8(ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"" + WideToUtf8(err) + "\"}");
        return ok ? 0 : 1;
    }

    PrintUtf8("{\"ok\":false,\"error\":\"unknown command\"}");
    PrintUsage();
    return 2;
}
