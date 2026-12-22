#pragma once

#include <windows.h>
#include <guiddef.h>

namespace yim {

// {00902698-F97E-4ED9-9BD3-55CCB3CCDAD8}
inline const CLSID kClsidTextService = {0x00902698, 0xF97E, 0x4ED9, {0x9B, 0xD3, 0x55, 0xCC, 0xB3, 0xCC, 0xDA, 0xD8}};

// {DCE18A93-AC73-40DE-A7F5-B3FFAB174CE8}
inline const GUID kGuidProfile = {0xDCE18A93, 0xAC73, 0x40DE, {0xA7, 0xF5, 0xB3, 0xFF, 0xAB, 0x17, 0x4C, 0xE8}};

constexpr LANGID kLangIdZhCn = MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED);
constexpr wchar_t kTipDescription[] = L"YIM 中文输入法";
constexpr wchar_t kDllFileName[] = L"YimIme.dll";
constexpr wchar_t kClsidString[] = L"{00902698-F97E-4ED9-9BD3-55CCB3CCDAD8}";
constexpr wchar_t kProfileGuidString[] = L"{DCE18A93-AC73-40DE-A7F5-B3FFAB174CE8}";

}  // namespace yim
