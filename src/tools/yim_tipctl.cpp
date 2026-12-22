// yim_tipctl.exe — small diagnostic/activation helper for the YIM TIP profile.
//   yim_tipctl list      enumerate zh-CN TSF language profiles and mark YIM
//   yim_tipctl activate  activate the YIM profile for the current user
//   yim_tipctl info      show whether YIM is registered/enabled/active
#include <windows.h>
#include <msctf.h>
#include <objbase.h>
#include <wrl/client.h>

#include <cstdio>
#include <string>

#include "tsf/guids.h"

using Microsoft::WRL::ComPtr;

namespace {

std::string GuidToString(REFGUID g) {
    wchar_t buf[64];
    StringFromGUID2(g, buf, 64);
    char out[64];
    WideCharToMultiByte(CP_ACP, 0, buf, -1, out, sizeof(out), nullptr, nullptr);
    return out;
}

bool SameGuid(REFGUID a, REFGUID b) {
    return IsEqualGUID(a, b) != 0;
}

void Print(const std::string& s) {
    std::fwrite(s.data(), 1, s.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    std::wstring cmd = argc > 1 ? argv[1] : L"info";
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    (void)hrCo;

    ComPtr<ITfInputProcessorProfiles> profiles;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&profiles));
    if (FAILED(hr) || !profiles) {
        Print("ERROR: cannot create ITfInputProcessorProfiles");
        return 2;
    }

    ComPtr<ITfInputProcessorProfileMgr> profileMgr;
    HRESULT hrMgr = profiles.As(&profileMgr);

    if (cmd == L"activate") {
        if (SUCCEEDED(hrMgr) && profileMgr) {
            hr = profileMgr->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, yim::kLangIdZhCn, yim::kClsidTextService,
                                             yim::kGuidProfile, nullptr, TF_IPPMF_FORPROCESS | TF_IPPMF_FORSESSION);
        } else {
            hr = profiles->ActivateLanguageProfile(yim::kClsidTextService, yim::kLangIdZhCn, yim::kGuidProfile);
        }
        char buf[128];
        std::snprintf(buf, sizeof(buf), "activate hr=0x%08lX", static_cast<unsigned long>(hr));
        Print(buf);
        return SUCCEEDED(hr) ? 0 : 1;
    }

    if (cmd == L"deactivate") {
        if (SUCCEEDED(hrMgr) && profileMgr) {
            hr = profileMgr->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, yim::kLangIdZhCn, yim::kClsidTextService,
                                               yim::kGuidProfile, nullptr, TF_IPPMF_FORPROCESS | TF_IPPMF_FORSESSION);
        } else {
            hr = E_NOTIMPL;
        }
        char buf[128];
        std::snprintf(buf, sizeof(buf), "deactivate hr=0x%08lX", static_cast<unsigned long>(hr));
        Print(buf);
        return SUCCEEDED(hr) ? 0 : 1;
    }

    if (cmd == L"enable" || cmd == L"disable") {
        BOOL enable = cmd == L"enable" ? TRUE : FALSE;
        hr = profiles->EnableLanguageProfile(yim::kClsidTextService, yim::kLangIdZhCn, yim::kGuidProfile, enable);
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s hr=0x%08lX", cmd == L"enable" ? "enable" : "disable",
                      static_cast<unsigned long>(hr));
        Print(buf);
        return SUCCEEDED(hr) ? 0 : 1;
    }

    bool found = false;
    LANGID activeLang = 0;
    GUID activeProfile{};
    HRESULT hrActive = profiles->GetActiveLanguageProfile(yim::kClsidTextService, &activeLang, &activeProfile);
    bool active = SUCCEEDED(hrActive) && activeLang == yim::kLangIdZhCn && SameGuid(activeProfile, yim::kGuidProfile);

    ComPtr<IEnumTfLanguageProfiles> enumerator;
    hr = profiles->EnumLanguageProfiles(yim::kLangIdZhCn, &enumerator);
    if (SUCCEEDED(hr) && enumerator) {
        TF_LANGUAGEPROFILE item{};
        ULONG fetched = 0;
        while (enumerator->Next(1, &item, &fetched) == S_OK && fetched == 1) {
            BOOL enabled = FALSE;
            profiles->IsEnabledLanguageProfile(item.clsid, item.langid, item.guidProfile, &enabled);
            const bool isYim = SameGuid(item.clsid, yim::kClsidTextService) && SameGuid(item.guidProfile, yim::kGuidProfile);
            std::string line = std::string(isYim ? "* " : "  ") + "profile=" + GuidToString(item.guidProfile) +
                               " clsid=" + GuidToString(item.clsid) + " enabled=" + (enabled ? "1" : "0") +
                               " active=" + (item.fActive ? "1" : "0");
            if (isYim) {
                found = true;
                BSTR desc = nullptr;
                if (SUCCEEDED(profiles->GetLanguageProfileDescription(item.clsid, item.langid, item.guidProfile, &desc)) &&
                    desc) {
                    char utf8[256];
                    int n = WideCharToMultiByte(CP_UTF8, 0, desc, -1, utf8, sizeof(utf8), nullptr, nullptr);
                    if (n > 0) line += std::string(" desc=") + std::string(utf8, static_cast<size_t>(n - 1));
                    SysFreeString(desc);
                }
            }
            Print(line);
        }
    }

    if (SUCCEEDED(hrMgr) && profileMgr) {
        TF_INPUTPROCESSORPROFILE activeInfo{};
        if (SUCCEEDED(profileMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &activeInfo))) {
            bool mgrActive = SameGuid(activeInfo.clsid, yim::kClsidTextService) &&
                             SameGuid(activeInfo.guidProfile, yim::kGuidProfile);
            Print("keyboard_active=" + GuidToString(activeInfo.clsid) + "/" + GuidToString(activeInfo.guidProfile) +
                  " is_yim=" + (mgrActive ? "1" : "0"));
            active = active || mgrActive;
        }
    }

    Print(std::string("yim_registered=") + (found ? "1" : "0") + " active=" + (active ? "1" : "0"));
    return found ? 0 : 1;
}
