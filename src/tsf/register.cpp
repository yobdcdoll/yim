// TSF TIP registration:
//   * COM class: HKCR\CLSID\{...}\InprocServer32 (Apartment)
//   * TSF categories via ITfCategoryMgr (keyboard TIP, UI elements, immersive support)
//   * Language profile via ITfInputProcessorProfiles (zh-CN) + registry fallback
#include "register.h"

#include <msctf.h>
#include <wrl/client.h>

#include <cstdio>
#include <cwchar>
#include <string>

#include "common/paths.h"
#include "common/utf.h"
#include "tsf/guids.h"
#include "tsf/module_state.h"

using Microsoft::WRL::ComPtr;

namespace yim {

namespace {

#if defined(_WIN64)
constexpr REGSAM kRegView = KEY_WOW64_64KEY;
#else
constexpr REGSAM kRegView = 0;
#endif

void LogReg(const std::string& line) {
    AppendLog(L"ime.log", "reg: " + line);
}

std::wstring HexHr(HRESULT hr) {
    wchar_t buf[24];
    std::swprintf(buf, 24, L"0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

std::wstring GetSelfDllPath() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&RegisterTextService), &module);
    wchar_t buffer[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(module, buffer, static_cast<DWORD>(_countof(buffer)));
    return std::wstring(buffer, n);
}

std::wstring ClsidKeyPath() {
    return std::wstring(L"CLSID\\") + kClsidString;
}

HRESULT SetRegString(HKEY root, const std::wstring& subKey, const wchar_t* valueName, const std::wstring& data) {
    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(root, subKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE | kRegView, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);
    DWORD bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
    rc = RegSetValueExW(key, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()), bytes);
    RegCloseKey(key);
    return HRESULT_FROM_WIN32(rc);
}

HRESULT SetRegDword(HKEY root, const std::wstring& subKey, const wchar_t* valueName, DWORD value) {
    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(root, subKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE | kRegView, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);
    rc = RegSetValueExW(key, valueName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    return HRESULT_FROM_WIN32(rc);
}

const GUID* const kCategories[] = {
    &GUID_TFCAT_TIP_KEYBOARD,
    &GUID_TFCAT_TIPCAP_UIELEMENTENABLED,
    &GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT,
};

// Extra registry entries ensure the profile is visible even if the legacy profile COM
// API behaves differently across Windows builds. Values mirror what the API writes.
HRESULT EnsureProfileRegistryEntries() {
    const std::wstring tipKey = std::wstring(L"SOFTWARE\\Microsoft\\CTF\\TIP\\") + kClsidString;
    const std::wstring profileKey =
        tipKey + L"\\LanguageProfile\\0x00000804\\" + kProfileGuidString;
    HRESULT hr1 = SetRegDword(HKEY_LOCAL_MACHINE, tipKey, L"Enable", 1);
    HRESULT hr2 = SetRegString(HKEY_LOCAL_MACHINE, profileKey, L"Description", kTipDescription);
    HRESULT hr3 = SetRegDword(HKEY_LOCAL_MACHINE, profileKey, L"Enable", 1);
    if (FAILED(hr1) || FAILED(hr2) || FAILED(hr3)) {
        LogReg("profile registry fallback failed: " + WideToUtf8(HexHr(FAILED(hr1) ? hr1 : FAILED(hr2) ? hr2 : hr3)));
        return FAILED(hr1) ? hr1 : FAILED(hr2) ? hr2 : hr3;
    }
    return S_OK;
}

struct ScopedCom {
    bool initialized = false;
    ScopedCom() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        initialized = SUCCEEDED(hr);
    }
    ~ScopedCom() {
        if (initialized) CoUninitialize();
    }
};

}  // namespace

HRESULT RegisterTextService() {
    ScopedCom com;
    const std::wstring dllPath = GetSelfDllPath();
    LogReg("registering " + WideToUtf8(dllPath));

    // 1. COM class registration.
    const std::wstring clsidKey = ClsidKeyPath();
    HRESULT hr = SetRegString(HKEY_CLASSES_ROOT, clsidKey, nullptr, kTipDescription);
    if (FAILED(hr)) {
        LogReg("failed to write CLSID key");
        return hr;
    }
    hr = SetRegString(HKEY_CLASSES_ROOT, clsidKey + L"\\InprocServer32", nullptr, dllPath);
    if (FAILED(hr)) {
        LogReg("failed to write InprocServer32");
        return hr;
    }
    hr = SetRegString(HKEY_CLASSES_ROOT, clsidKey + L"\\InprocServer32", L"ThreadingModel", L"Apartment");
    if (FAILED(hr)) {
        LogReg("failed to write ThreadingModel");
        return hr;
    }

    // 2. TSF category registration.
    ComPtr<ITfCategoryMgr> categoryMgr;
    hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&categoryMgr));
    if (SUCCEEDED(hr) && categoryMgr) {
        for (const GUID* category : kCategories) {
            HRESULT hrCat = categoryMgr->RegisterCategory(kClsidTextService, *category, kClsidTextService);
            if (FAILED(hrCat)) LogReg("RegisterCategory failed: " + WideToUtf8(HexHr(hrCat)));
        }
    } else {
        LogReg("CoCreateInstance(CLSID_TF_CategoryMgr) failed: " + WideToUtf8(HexHr(hr)));
    }

    // 3. Language profile (zh-CN) via the legacy profile API used by classic TIPs.
    ComPtr<ITfInputProcessorProfiles> profiles;
    hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (SUCCEEDED(hr) && profiles) {
        HRESULT hrRegister = profiles->Register(kClsidTextService);
        if (FAILED(hrRegister)) LogReg("ITfInputProcessorProfiles::Register failed: " + WideToUtf8(HexHr(hrRegister)));

        // Make repeated registration idempotent, then add the profile fresh.
        profiles->RemoveLanguageProfile(kClsidTextService, kLangIdZhCn, kGuidProfile);
        HRESULT hrAdd = profiles->AddLanguageProfile(kClsidTextService, kLangIdZhCn, kGuidProfile, kTipDescription,
                                                     static_cast<ULONG>(wcslen(kTipDescription)), nullptr, 0, 0);
        if (FAILED(hrAdd)) LogReg("AddLanguageProfile failed: " + WideToUtf8(HexHr(hrAdd)));
        HRESULT hrEnable = profiles->EnableLanguageProfile(kClsidTextService, kLangIdZhCn, kGuidProfile, TRUE);
        if (FAILED(hrEnable)) LogReg("EnableLanguageProfile failed: " + WideToUtf8(HexHr(hrEnable)));
        HRESULT hrDefault = profiles->EnableLanguageProfileByDefault(kClsidTextService, kLangIdZhCn, kGuidProfile, TRUE);
        if (FAILED(hrDefault)) LogReg("EnableLanguageProfileByDefault failed: " + WideToUtf8(HexHr(hrDefault)));
    } else {
        LogReg("CoCreateInstance(CLSID_TF_InputProcessorProfiles) failed: " + WideToUtf8(HexHr(hr)));
    }

    // 4. Registry fallback for the language profile / enable flag.
    HRESULT hrProfile = EnsureProfileRegistryEntries();
    if (FAILED(hrProfile)) {
        LogReg("failed to ensure profile registry entries");
        return hrProfile;
    }

    LogReg("registration complete");
    return S_OK;
}

HRESULT UnregisterTextService() {
    ScopedCom com;
    LogReg("unregistering");

    ComPtr<ITfInputProcessorProfiles> profiles;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (SUCCEEDED(hr) && profiles) {
        profiles->RemoveLanguageProfile(kClsidTextService, kLangIdZhCn, kGuidProfile);
        HRESULT hrUnreg = profiles->Unregister(kClsidTextService);
        if (FAILED(hrUnreg)) LogReg("profiles->Unregister failed: " + WideToUtf8(HexHr(hrUnreg)));
    }

    ComPtr<ITfCategoryMgr> categoryMgr;
    hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&categoryMgr));
    if (SUCCEEDED(hr) && categoryMgr) {
        for (const GUID* category : kCategories) {
            categoryMgr->UnregisterCategory(kClsidTextService, *category, kClsidTextService);
        }
    }

    // Remove any leftover keys (CLSID, TSF TIP/profile data).
    std::wstring clsidKey = ClsidKeyPath();
    LONG rc1 = RegDeleteTreeW(HKEY_CLASSES_ROOT, clsidKey.c_str());
    std::wstring tipKey = std::wstring(L"SOFTWARE\\Microsoft\\CTF\\TIP\\") + kClsidString;
    LONG rc2 = RegDeleteTreeW(HKEY_LOCAL_MACHINE, tipKey.c_str());
    LONG rc3 = RegDeleteTreeW(HKEY_CURRENT_USER, tipKey.c_str());
    (void)rc1;
    (void)rc2;
    (void)rc3;

    LogReg("unregistration complete");
    return S_OK;
}

}  // namespace yim
