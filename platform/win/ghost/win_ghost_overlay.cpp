#include "platform/win/ghost/win_ghost_overlay.h"
#include "core/text/utf.h"
#include <algorithm>
#include <cmath>
#include <d2d1.h>
#include <dwrite.h>
#include <map>

namespace {
constexpr UINT kMsgApply = WM_APP + 1;
constexpr UINT kMsgQuit = WM_APP + 2;
constexpr wchar_t kClassName[] = L"InlineGhostOverlay";
constexpr int kPad = 3; // room for the soft shadow, in DIPs
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
double sane(double size) { return (size >= 6.0 && size <= 144.0) ? size : 14.0; }
} // namespace

struct WinGhostOverlay::Renderer {
    ComPtr<IDWriteFactory> dwrite;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<ID2D1DCRenderTarget> target;
    std::mutex formatMutex;
    std::map<std::pair<std::wstring, int>, ComPtr<IDWriteTextFormat>> formats;

    Renderer() {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite.put()));
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, d2d.putVoid());
    }

    std::wstring resolveFamily(const std::string& requested) {
        std::wstring family = utf8ToWide(requested);
        ComPtr<IDWriteFontCollection> fonts;
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (!family.empty() && dwrite && SUCCEEDED(dwrite->GetSystemFontCollection(fonts.put(), FALSE)) && fonts) {
            fonts->FindFamilyName(family.c_str(), &index, &exists);
        }
        return exists ? family : L"Segoe UI";
    }

    ComPtr<IDWriteTextFormat> format(const std::string& font, double size) {
        std::lock_guard<std::mutex> lock(formatMutex);
        const auto key = std::make_pair(utf8ToWide(font), static_cast<int>(std::lround(size * 8)));
        const auto it = formats.find(key);
        if (it != formats.end()) return it->second;
        ComPtr<IDWriteTextFormat> f;
        if (dwrite) {
            dwrite->CreateTextFormat(resolveFamily(font).c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, static_cast<FLOAT>(size), L"en-us", f.put());
        }
        if (f) f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (formats.size() > 32) formats.clear();
        formats[key] = f;
        return f;
    }

    ComPtr<IDWriteTextLayout> layout(const std::wstring& text, const std::string& font, double size) {
        ComPtr<IDWriteTextLayout> l;
        ComPtr<IDWriteTextFormat> f = format(font, size);
        if (f) dwrite->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), f.get(), 10000.0f, 1000.0f, l.put());
        return l;
    }

    bool draw(HWND window, const GhostLayoutResult& g) {
        const double s = std::max(0.5, g.displayScale);
        const int w = static_cast<int>(std::ceil((g.boundingBox.width + 8 + 2 * kPad) * s));
        const int h = static_cast<int>(std::ceil((g.boundingBox.height + 2 * kPad) * s));
        if (w <= 0 || h <= 0 || w > 8000 || h > 4000 || !d2d) return false;
        const int left = static_cast<int>(std::lround((g.boundingBox.x - kPad) * s));
        const int top = static_cast<int>(std::lround((g.boundingBox.y - kPad) * s));

        HDC screen = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(screen);
        BITMAPINFO bi = {};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(mem, bmp);
        bool ok = false;

        if (!target) {
            const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
            d2d->CreateDCRenderTarget(&props, target.put());
        }
        const RECT rc{0, 0, w, h};
        if (bmp && target && SUCCEEDED(target->BindDC(mem, &rc))) {
            const uint32_t c = g.textColorRGBA ? g.textColorRGBA : 0x1F2937FFu;
            const float r = static_cast<float>((c >> 24) & 0xFF) / 255.0f, gr = static_cast<float>((c >> 16) & 0xFF) / 255.0f,
                        b = static_cast<float>((c >> 8) & 0xFF) / 255.0f;
            const float alpha = g.styleMode == 0 ? 0.45f : g.styleMode == 2 ? 0.85f : 0.65f;
            const bool darkText = r * 0.299f + gr * 0.587f + b * 0.114f < 0.5f;
            ComPtr<ID2D1SolidColorBrush> ink, halo;
            const D2D1_COLOR_F inkColor = {r, gr, b, alpha};
            const D2D1_COLOR_F haloColor = darkText ? D2D1_COLOR_F{1, 1, 1, 0.30f} : D2D1_COLOR_F{0, 0, 0, 0.40f};
            target->CreateSolidColorBrush(&inkColor, nullptr, ink.put());
            target->CreateSolidColorBrush(&haloColor, nullptr, halo.put());
            target->BeginDraw();
            target->Clear(D2D1::ColorF(0, 0, 0, 0));
            target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE); // ClearType cannot blend onto transparency
            target->SetTransform(D2D1::Matrix3x2F::Scale(static_cast<float>(s), static_cast<float>(s)));
            for (const GhostLineRun& run : g.lines) {
                ComPtr<IDWriteTextLayout> l = layout(run.text, g.fontName, sane(g.fontSize));
                if (!l || !ink || !halo) continue;
                DWRITE_TEXT_METRICS m = {};
                l->GetMetrics(&m);
                const float x = static_cast<float>(run.x - g.boundingBox.x + kPad);
                const float y = static_cast<float>(run.y - g.boundingBox.y + kPad + (run.height - m.height) / 2.0);
                target->DrawTextLayout(D2D1::Point2F(x, y + 0.6f), l.get(), halo.get());
                target->DrawTextLayout(D2D1::Point2F(x, y), l.get(), ink.get());
            }
            const HRESULT hr = target->EndDraw();
            if (hr == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) target.reset();
            if (SUCCEEDED(hr)) {
                POINT dst{left, top}, src{0, 0};
                SIZE size{w, h};
                BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                ok = UpdateLayeredWindow(window, screen, &dst, &size, mem, &src, 0, &blend, ULW_ALPHA) != FALSE;
            }
        }
        SelectObject(mem, old);
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        return ok;
    }
};

WinGhostOverlay::WinGhostOverlay() : renderer_(std::make_unique<Renderer>()) {
    UniqueHandle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    thread_ = std::thread(&WinGhostOverlay::threadMain, this, ready.get());
    WaitForSingleObject(ready.get(), 5000);
}

WinGhostOverlay::~WinGhostOverlay() {
    if (HWND w = window_.load()) PostMessageW(w, kMsgQuit, 0, 0);
    if (thread_.joinable()) thread_.join();
}

void WinGhostOverlay::threadMain(HANDLE ready) {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // we place pixels ourselves
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = &WinGhostOverlay::wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClassName;
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                             kClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    if (w) {
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        SetWindowDisplayAffinity(w, WDA_EXCLUDEFROMCAPTURE);
    }
    window_.store(w);
    SetEvent(ready);
    MSG msg;
    while (w && GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    window_.store(nullptr);
}

LRESULT CALLBACK WinGhostOverlay::wndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<WinGhostOverlay*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    switch (msg) {
        case kMsgApply: if (self) self->apply(); return 0;
        case kMsgQuit: DestroyWindow(w); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        default: return DefWindowProcW(w, msg, wp, lp);
    }
}

void WinGhostOverlay::apply() {
    std::optional<GhostLayoutResult> next;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!dirty_) return; // several updates collapsed into one
        dirty_ = false;
        next = wanted_;
    }
    HWND w = window_.load();
    if (next && renderer_->draw(w, *next)) {
        if (!shown_.exchange(true)) {
            SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    } else if (shown_.exchange(false)) {
        ShowWindow(w, SW_HIDE);
    }
}

void WinGhostOverlay::showLayout(const GhostLayoutResult& layout, uint64_t) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (layout.valid && !layout.lines.empty()) wanted_ = layout;
        else wanted_.reset();
        dirty_ = true;
    }
    PostMessageW(window_.load(), kMsgApply, 0, 0);
}

void WinGhostOverlay::hide() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!wanted_) return; // called on almost every key: cost nothing when nothing is showing
        wanted_.reset();
        dirty_ = true;
    }
    PostMessageW(window_.load(), kMsgApply, 0, 0);
}

void WinGhostOverlay::advanceLayout(double deltaX, const std::wstring& remainingText) {
    if (deltaX <= 0.0 || remainingText.empty()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!wanted_ || wanted_->lines.empty()) return;
        GhostLayoutResult& g = *wanted_;
        if (g.lines.size() == 1) {
            g.lines[0].text = remainingText;
            g.lines[0].x += deltaX;
            g.boundingBox.x += deltaX;
            g.boundingBox.width = std::max(4.0, g.boundingBox.width - deltaX);
        } else { // wrapped: shorten the first line only and leave the rest where it is
            std::wstring& first = g.lines[0].text;
            size_t rest = 0;
            for (size_t i = 1; i < g.lines.size(); ++i) rest += g.lines[i].text.size() + 1;
            first = remainingText.size() > rest ? remainingText.substr(0, remainingText.size() - rest) : std::wstring();
            g.lines[0].x += deltaX;
        }
        dirty_ = true;
    }
    PostMessageW(window_.load(), kMsgApply, 0, 0);
}

double WinGhostOverlay::measureTextWidth(const std::wstring& text, const std::string& fontName, double fontSize) {
    if (text.empty()) return 0.0;
    ComPtr<IDWriteTextLayout> l = renderer_->layout(text, fontName, sane(fontSize));
    DWRITE_TEXT_METRICS m = {};
    if (!l || FAILED(l->GetMetrics(&m))) return static_cast<double>(text.size()) * sane(fontSize) * 0.55;
    return m.widthIncludingTrailingWhitespace;
}
