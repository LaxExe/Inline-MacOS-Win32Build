#pragma once

// Character classification with identical results on every platform.
// The C library versions depend on the process locale, and on Windows the default "C" locale does not
// case-map accented letters at all. ASCII takes a branch-only fast path because these run per keystroke.

#include <cwctype>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <xlocale.h>
#endif

namespace chars {

inline bool isAscii(wchar_t c) { return static_cast<unsigned long>(c) < 0x80UL; }

#ifdef _WIN32
inline WORD type1(wchar_t c) {
    WORD t = 0;
    return GetStringTypeW(CT_CTYPE1, &c, 1, &t) ? t : WORD{0};
}
inline wchar_t mapCase(wchar_t c, DWORD flags) {
    wchar_t out = c;
    return LCMapStringEx(LOCALE_NAME_INVARIANT, flags, &c, 1, &out, 1, nullptr, nullptr, 0) == 1 ? out : c;
}
#endif

#ifndef _WIN32
inline locale_t utf8Locale() {
    static const locale_t loc = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", nullptr);
    return loc;
}
#endif

inline bool isDigit(wchar_t c) { return c >= L'0' && c <= L'9'; }

inline bool isHexDigit(wchar_t c) {
    return isDigit(c) || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
}

inline bool isLower(wchar_t c) {
    if (isAscii(c)) return c >= L'a' && c <= L'z';
#ifdef _WIN32
    return (type1(c) & C1_LOWER) != 0;
#else
    return iswlower_l(static_cast<wint_t>(c), utf8Locale()) != 0;
#endif
}

inline bool isUpper(wchar_t c) {
    if (isAscii(c)) return c >= L'A' && c <= L'Z';
#ifdef _WIN32
    return (type1(c) & C1_UPPER) != 0;
#else
    return iswupper_l(static_cast<wint_t>(c), utf8Locale()) != 0;
#endif
}

inline bool isAlpha(wchar_t c) {
    if (isAscii(c)) return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
#ifdef _WIN32
    return (type1(c) & C1_ALPHA) != 0;
#else
    return iswalpha_l(static_cast<wint_t>(c), utf8Locale()) != 0;
#endif
}

inline bool isAlnum(wchar_t c) { return isDigit(c) || isAlpha(c); }

inline wchar_t toLower(wchar_t c) {
    if (isAscii(c)) return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + 32) : c;
#ifdef _WIN32
    return mapCase(c, LCMAP_LOWERCASE);
#else
    return static_cast<wchar_t>(towlower_l(static_cast<wint_t>(c), utf8Locale()));
#endif
}

inline wchar_t toUpper(wchar_t c) {
    if (isAscii(c)) return (c >= L'a' && c <= L'z') ? static_cast<wchar_t>(c - 32) : c;
#ifdef _WIN32
    return mapCase(c, LCMAP_UPPERCASE);
#else
    return static_cast<wchar_t>(towupper_l(static_cast<wint_t>(c), utf8Locale()));
#endif
}

} // namespace chars
