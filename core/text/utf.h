#pragma once

#include <string>

// UTF-8 <-> wide conversion that handles both 16-bit (Windows) and 32-bit (macOS) wchar_t,
// including characters outside the BMP. Malformed input is skipped, never read past the end.
std::string wideToUtf8(const std::wstring& ws);
std::wstring utf8ToWide(const std::string& s);
