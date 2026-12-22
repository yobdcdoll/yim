// YimIme.dll entry points and COM exports. Exported names are listed in YimIme.def.
#include <windows.h>
#include <objbase.h>
#include <unknwn.h>

#include <new>

#include "tsf/classfactory.h"
#include "tsf/guids.h"
#include "tsf/module_state.h"
#include "tsf/register.h"

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (rclsid != yim::kClsidTextService) return CLASS_E_CLASSNOTAVAILABLE;

    yim::ClassFactory* factory = new (std::nothrow) yim::ClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow(void) {
    return yim::CanUnloadNow() ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer(void) {
    return yim::RegisterTextService();
}

STDAPI DllUnregisterServer(void) {
    return yim::UnregisterTextService();
}
