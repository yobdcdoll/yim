#pragma once

#include <windows.h>

namespace yim {

// Called by DllRegisterServer / DllUnregisterServer (regsvr32).
HRESULT RegisterTextService();
HRESULT UnregisterTextService();

}  // namespace yim
