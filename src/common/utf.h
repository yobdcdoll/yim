#pragma once

#include <string>
#include <string_view>

namespace yim {

std::wstring Utf8ToWide(std::string_view utf8);
std::string WideToUtf8(std::wstring_view wide);
std::wstring ToLowerAscii(std::wstring value);
std::wstring TrimAscii(const std::wstring& value);
bool IsAsciiAlpha(wchar_t c);

}  // namespace yim
