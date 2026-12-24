#include "platform/win/inject/win_text_swap.h"
#include <algorithm>
#include <richedit.h>
#include <vector>

namespace {

constexpr UINT kTimeoutMs = 30;     // a healthy app answers in microseconds
constexpr UINT kRecoverMs = 300;    // once an edit has begun, finding out how it ended is worth a wait
constexpr LONGLONG kLastKeyWaitUs = 6000; // the app may still be handling the key before this one
constexpr LRESULT kMaxLine = 4000;

LONGLONG nowUs() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return t.QuadPart * 1000000 / f.QuadPart;
}

struct Selection {
    DWORD from = 0, to = 0;
};

// SMTO_BLOCK: nothing else may run on the hook thread while it waits.
bool ask(HWND box, UINT msg, WPARAM wp, LPARAM lp, LRESULT* answer = nullptr, UINT timeout = kTimeoutMs) {
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutW(box, msg, wp, lp, SMTO_BLOCK | SMTO_ABORTIFHUNG, timeout, &result)) return false;
    if (answer) *answer = static_cast<LRESULT>(result);
    return true;
}

bool selection(HWND box, Selection& s, UINT timeout = kTimeoutMs) {
    return ask(box, EM_GETSEL, reinterpret_cast<WPARAM>(&s.from), reinterpret_cast<LPARAM>(&s.to), nullptr, timeout);
}

// Up to `want` characters before the caret. Long lines wrap into several, which are joined again; a real line break ends
// the search, so the result can be shorter.
bool textBefore(HWND box, DWORD caret, size_t want, std::wstring& out) {
    out.clear();
    LRESULT line = 0;
    if (!ask(box, EM_LINEFROMCHAR, caret, 0, &line)) return false;
    auto end = static_cast<LRESULT>(caret);
    for (int joined = 0; line >= 0 && joined < 4 && out.size() < want; ++joined, --line) {
        LRESULT start = 0, length = 0, copied = 0;
        if (!ask(box, EM_LINEINDEX, static_cast<WPARAM>(line), 0, &start) || start < 0 ||
            !ask(box, EM_LINELENGTH, static_cast<WPARAM>(start), 0, &length) || length > kMaxLine) return false;
        if (start + length < end) break; // a line break lies between
        std::vector<wchar_t> buffer(static_cast<size_t>(length) + 2, L'\0');
        buffer[0] = static_cast<wchar_t>(length + 1); // the message reads its limit from here
        if (!ask(box, EM_GETLINE, static_cast<WPARAM>(line), reinterpret_cast<LPARAM>(buffer.data()), &copied)) return false;
        const LRESULT column = end - start;
        if (column > copied) return false;
        out.insert(0, buffer.data(), static_cast<size_t>(column));
        end = start;
    }
    if (out.size() > want) out.erase(0, out.size() - want);
    return !out.empty();
}

} // namespace

bool isNativeTextBoxClass(const std::wstring& c) {
    std::wstring s = c;
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) { return ch >= L'A' && ch <= L'Z' ? static_cast<wchar_t>(ch + 32) : ch; });
    return s == L"edit" || s == L"richedit20w" || s == L"richedit50w" || s == L"richeditd2dpt" || s == L"richedit60w";
}

WinTextSwap::Result WinTextSwap::replace(const std::wstring& before, int count, const std::wstring& text) {
    if (before.empty() || count <= 0 || static_cast<size_t>(count) > before.size()) return Result::NotPossible;
    GUITHREADINFO gui = {};
    gui.cbSize = sizeof(gui);
    if (!GetGUIThreadInfo(0, &gui) || !gui.hwndFocus || (gui.hwndFocus == slow_ && GetTickCount64() < slowUntil_)) return Result::NotPossible;
    const HWND box = gui.hwndFocus;
    wchar_t cls[64] = {};
    GetClassNameW(box, cls, 64);
    if (!isNativeTextBoxClass(cls)) return Result::NotPossible;
    DWORD pid = 0;
    GetWindowThreadProcessId(box, &pid);
    if (pid == GetCurrentProcessId() || (GetWindowLongW(box, GWL_STYLE) & (ES_READONLY | ES_PASSWORD))) return Result::NotPossible;

    // The app must agree about what is in front of the caret, down to the last key typed.
    Selection s;
    bool agrees = false;
    const LONGLONG giveUp = nowUs() + kLastKeyWaitUs;
    for (bool first = true; !agrees && (first || nowUs() < giveUp); first = false) {
        if (!first) Sleep(0); // Sleep(1) can take 15 ms
        if (!selection(box, s)) {
            avoidForNow(box);
            return Result::NotPossible;
        }
        if (s.from != s.to) return Result::Refused;
        std::wstring found;
        agrees = textBefore(box, s.to, before.size(), found) && found == before;
    }
    if (!agrees) return Result::NotPossible;

    // From here on the app may act on a request it did not answer in time, so ask what happened rather than assume.
    const DWORD from = s.to - static_cast<DWORD>(count);
    Selection now;
    if (!ask(box, EM_SETSEL, from, static_cast<LPARAM>(s.to))) {
        avoidForNow(box);
        return !selection(box, now, kRecoverMs) || (now.from == from && now.to == s.to) ? Result::SelectedForTyping : Result::NotPossible;
    }
    (void)ask(box, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
    if (!selection(box, now, kRecoverMs) || now.from != from || now.to != s.to) return Result::Done;
    avoidForNow(box); // it selects but does not replace: use keys in this box from now on
    return Result::SelectedForTyping;
}
