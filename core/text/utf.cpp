#include "core/text/utf.h"
#include <cstdint>

std::string wideToUtf8(const std::wstring& ws) {
    std::string out;
    out.reserve(ws.size());
    for (size_t i = 0; i < ws.size(); ++i) {
        uint32_t cp = static_cast<uint32_t>(ws[i]);
        if (sizeof(wchar_t) == 2) cp &= 0xFFFFu;
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            const uint32_t lo = (i + 1 < ws.size()) ? (static_cast<uint32_t>(ws[i + 1]) & 0xFFFFu) : 0;
            if (lo < 0xDC00 || lo > 0xDFFF) continue;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            ++i;
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            continue;
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x110000) {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    std::wstring ws;
    ws.reserve(s.size());
    const size_t len = s.size();
    auto cont = [&](size_t i) { return static_cast<uint32_t>(static_cast<unsigned char>(s[i]) & 0x3F); };
    for (size_t i = 0; i < len;) {
        const uint32_t c = static_cast<unsigned char>(s[i]);
        const size_t need = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (need == 0) { ++i; continue; }
        if (i + need > len) break;
        uint32_t cp = c;
        if (need == 2) cp = ((c & 0x1F) << 6) | cont(i + 1);
        else if (need == 3) cp = ((c & 0x0F) << 12) | (cont(i + 1) << 6) | cont(i + 2);
        else if (need == 4) cp = ((c & 0x07) << 18) | (cont(i + 1) << 12) | (cont(i + 2) << 6) | cont(i + 3);
        if (cp > 0xFFFF && sizeof(wchar_t) == 2) {
            cp -= 0x10000;
            ws.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            ws.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            ws.push_back(static_cast<wchar_t>(cp));
        }
        i += need;
    }
    return ws;
}
