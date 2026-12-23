#include "platform/win/caret/win_caret_tracker.h"
#include "core/text/utf.h"
#include "platform/win/focus/uia_text.h"
#include <algorithm>
#include <cmath>
#include <oleacc.h>
#include <shellscalingapi.h>

namespace {

constexpr int kDocumentChars = 1500;
constexpr int kTailChars = 160;

struct ThreadUia { // the ghost worker lives as long as the app, so one session per thread is enough
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    UiaSession session;
    ThreadUia() { session.open(150); }
    ~ThreadUia() {
        session = UiaSession{};
        if (com) CoUninitialize();
    }
};

struct PxRect { double x = 0, y = 0, w = 0, h = 0; };

bool plausible(const PxRect& r) {
    return std::isfinite(r.x) && std::isfinite(r.y) && r.h >= 6.0 && r.h <= 480.0 && r.w >= 0.0;
}

bool firstRect(IUIAutomationTextRange* range, PxRect& out) {
    SAFEARRAY* arr = nullptr;
    if (!range || FAILED(range->GetBoundingRectangles(&arr)) || !arr) return false;
    double* d = nullptr;
    LONG lo = 0, hi = -1;
    SafeArrayGetLBound(arr, 1, &lo);
    SafeArrayGetUBound(arr, 1, &hi);
    bool ok = false;
    if (hi - lo + 1 >= 4 && SUCCEEDED(SafeArrayAccessData(arr, reinterpret_cast<void**>(&d)))) {
        out = {d[0], d[1], d[2], d[3]};
        ok = plausible(out);
        SafeArrayUnaccessData(arr);
    }
    SafeArrayDestroy(arr);
    return ok;
}

ComPtr<IUIAutomationTextRange> grown(IUIAutomationTextRange* caret, TextPatternRangeEndpoint end, int by, int& moved) {
    ComPtr<IUIAutomationTextRange> r;
    moved = 0;
    if (FAILED(caret->Clone(r.put())) || !r) return {};
    r->MoveEndpointByUnit(end, TextUnit_Character, by, &moved);
    return r;
}

// UI Automation returns no rectangle for an empty range, so the caret is read off its neighbours.
bool caretFromNeighbours(IUIAutomationTextRange* caret, wchar_t previous, PxRect& out) {
    int moved = 0;
    PxRect r;
    if (previous != L'\n' && previous != L'\r' && previous != L'\0') {
        auto before = grown(caret, TextPatternRangeEndpoint_Start, -1, moved);
        if (moved == -1 && firstRect(before.get(), r)) { out = {r.x + r.w, r.y, 1.0, r.h}; return true; }
    }
    auto after = grown(caret, TextPatternRangeEndpoint_End, 1, moved);
    if (moved == 1 && firstRect(after.get(), r)) { out = {r.x, r.y, 1.0, r.h}; return true; }
    return false;
}

bool caretFromMsaa(HWND focus, PxRect& out) {
    ComPtr<IAccessible> acc;
    if (!focus || FAILED(AccessibleObjectFromWindow(focus, static_cast<DWORD>(OBJID_CARET), IID_IAccessible, acc.putVoid())) || !acc) return false;
    LONG x = 0, y = 0, w = 0, h = 0;
    VARIANT self;
    VariantInit(&self);
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    if (FAILED(acc->accLocation(&x, &y, &w, &h, self)) || (x == 0 && y == 0)) return false;
    out = {static_cast<double>(x), static_cast<double>(y), static_cast<double>(w), static_cast<double>(h)};
    return plausible(out);
}

bool caretFromWin32(const GUITHREADINFO& info, PxRect& out) {
    if (!info.hwndCaret) return false;
    POINT tl{info.rcCaret.left, info.rcCaret.top}, br{info.rcCaret.right, info.rcCaret.bottom};
    if (!ClientToScreen(info.hwndCaret, &tl) || !ClientToScreen(info.hwndCaret, &br)) return false;
    out = {static_cast<double>(tl.x), static_cast<double>(tl.y), static_cast<double>(br.x - tl.x), static_cast<double>(br.y - tl.y)};
    return plausible(out);
}

double scaleAt(double x, double y) {
    const POINT p{static_cast<LONG>(x), static_cast<LONG>(y)};
    UINT dx = 96, dy = 96;
    if (HMONITOR m = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST)) GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy);
    return std::max(1.0, dx / 96.0);
}

bool numberAttribute(IUIAutomationTextRange* r, TEXTATTRIBUTEID id, double& out) {
    VARIANT v;
    VariantInit(&v);
    bool ok = false;
    if (SUCCEEDED(r->GetAttributeValue(id, &v))) {
        if (v.vt == VT_R8) { out = v.dblVal; ok = true; }
        else if (v.vt == VT_I4) { out = v.lVal; ok = true; }
    }
    VariantClear(&v);
    return ok;
}

std::string stringAttribute(IUIAutomationTextRange* r, TEXTATTRIBUTEID id) {
    VARIANT v;
    VariantInit(&v);
    std::string out;
    if (SUCCEEDED(r->GetAttributeValue(id, &v)) && v.vt == VT_BSTR && v.bstrVal) out = wideToUtf8(v.bstrVal);
    VariantClear(&v);
    return out;
}

uint32_t rgbaFromColorRef(double value) {
    const auto c = static_cast<uint32_t>(value);
    return ((c & 0xFF) << 24) | (((c >> 8) & 0xFF) << 16) | (((c >> 16) & 0xFF) << 8) | 0xFFu;
}

double luminance(uint32_t rgba) {
    return (0.299 * ((rgba >> 24) & 0xFF) + 0.587 * ((rgba >> 16) & 0xFF) + 0.114 * ((rgba >> 8) & 0xFF)) / 255.0;
}

// Samples the pixels just right of the caret. This is what the ghost text is drawn on, whatever the app claims.
bool surfaceLooksDark(const PxRect& caret) {
    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    double sum = 0;
    int n = 0;
    for (int dx : {6, 14, 26, 40}) {
        const COLORREF c = GetPixel(screen, static_cast<int>(caret.x) + dx, static_cast<int>(caret.y + caret.h / 2));
        if (c == CLR_INVALID) continue;
        sum += luminance(rgbaFromColorRef(static_cast<double>(c)));
        ++n;
    }
    ReleaseDC(nullptr, screen);
    return n > 0 && sum / n < 0.45;
}

bool onlySpace(const std::wstring& s) {
    return std::all_of(s.begin(), s.end(), [](wchar_t c) {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x00A0 || c == 0x200B || c == 0xFEFF || c == 0x2060;
    });
}

} // namespace

uint32_t ghostTextColor(uint32_t reported, bool darkSurface) {
    const uint32_t fallback = darkSurface ? 0xE0E0E0FFu : 0x1F2937FFu;
    if (reported == 0) return fallback;
    const bool readable = darkSurface ? luminance(reported) > 0.5 : luminance(reported) < 0.6;
    return readable ? reported : fallback;
}

std::optional<CaretRect> WinCaretTracker::getCaretScreenRect() {
    const auto g = getCaretGeometry();
    return g ? std::optional<CaretRect>(g->caret) : std::nullopt;
}

std::optional<CaretGeometry> WinCaretTracker::getCaretGeometry() {
    thread_local ThreadUia uia;

    const HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(fg, &pid);
    if (!tid || pid == GetCurrentProcessId()) return std::nullopt;
    GUITHREADINFO info = {};
    info.cbSize = sizeof(info);
    GetGUIThreadInfo(tid, &info);

    ComPtr<IUIAutomationElement> el = uia.session.focusedElement();
    if (!el) return std::nullopt;
    BOOL password = TRUE;
    if (FAILED(el->get_CachedIsPassword(&password)) || password) return std::nullopt;

    CaretGeometry g;
    g.pid = static_cast<int>(pid);
    g.atEditableEnd = true;
    g.caretAtEOF = true;

    ComPtr<IUIAutomationTextPattern> pattern;
    bool selected = false;
    ComPtr<IUIAutomationTextRange> caret = caretRange(el.get(), pattern, selected);
    if (selected) return std::nullopt; // never suggest over a selection

    PxRect px;
    bool found = false;
    if (caret) {
        int moved = 0;
        g.documentContext = rangeText(grown(caret.get(), TextPatternRangeEndpoint_Start, -kDocumentChars, moved).get(), kDocumentChars * 2);
        g.textTail = g.documentContext.size() > kTailChars ? g.documentContext.substr(g.documentContext.size() - kTailChars) : g.documentContext;
        const std::wstring after = rangeText(grown(caret.get(), TextPatternRangeEndpoint_End, 120, moved).get(), 120);
        const size_t lineEnd = after.find_first_of(L"\r\n");
        g.atEditableEnd = onlySpace(after.substr(0, lineEnd));
        g.caretAtEOF = onlySpace(after);
        found = caretFromNeighbours(caret.get(), g.textTail.empty() ? L'\0' : g.textTail.back(), px);

        double v = 0;
        if (numberAttribute(caret.get(), UIA_FontSizeAttributeId, v) && v >= 5.0 && v <= 144.0) g.fontSize = v * 96.0 / 72.0;
        g.fontName = stringAttribute(caret.get(), UIA_FontNameAttributeId);
        if (numberAttribute(caret.get(), UIA_ForegroundColorAttributeId, v)) g.textColorRGBA = rgbaFromColorRef(v);
    }
    if (!found) found = caretFromMsaa(info.hwndFocus ? info.hwndFocus : fg, px);
    if (!found) found = caretFromWin32(info, px);
    if (!found) return std::nullopt;

    const double scale = scaleAt(px.x, px.y);
    g.displayScale = scale;
    g.textColorRGBA = ghostTextColor(g.textColorRGBA, surfaceLooksDark(px));

    RECT box = {};
    PxRect field{px.x - 20 * scale, px.y, 520 * scale, 200 * scale};
    if (SUCCEEDED(el->get_CachedBoundingRectangle(&box)) && box.right > box.left + 10 && box.bottom > box.top + 6 &&
        px.x >= box.left - 32 && px.x <= box.right + 32 && px.y >= box.top - 32 && px.y <= box.bottom + 32) {
        field = {static_cast<double>(box.left), static_cast<double>(box.top), static_cast<double>(box.right - box.left), static_cast<double>(box.bottom - box.top)};
    }

    CONTROLTYPEID type = 0;
    el->get_CachedControlType(&type);
    g.caret = {px.x / scale, px.y / scale, std::max(1.0, px.w / scale), px.h / scale};
    g.field = {field.x / scale, field.y / scale, field.w / scale, field.h / scale};
    g.lineHeight = g.caret.height;
    g.isSingleLine = type == UIA_ComboBoxControlTypeId || g.field.height <= 48.0;
    g.lineStartX = g.field.x + 6.0;

    if (caret && !g.isSingleLine) { // wrapped lines start where the current visual line starts
        ComPtr<IUIAutomationTextRange> line;
        PxRect r;
        if (SUCCEEDED(caret->Clone(line.put())) && line && SUCCEEDED(line->ExpandToEnclosingUnit(TextUnit_Line)) &&
            firstRect(line.get(), r) && r.x <= px.x + 2) {
            g.lineStartX = r.x / scale;
        }
    }
    return g;
}
