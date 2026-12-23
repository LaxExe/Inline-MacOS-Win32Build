#pragma once

#include "core/engine/engine_ports.h"
#include "platform/win/win_common.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

// Draws the suggestion in a transparent, click-through window that never takes focus and never appears in screen
// recordings. All window work happens on a private thread; callers only leave the latest state for it to pick up,
// so the keyboard hook is never made to wait for rendering.
class WinGhostOverlay final : public IGhostOverlay {
public:
    WinGhostOverlay();
    ~WinGhostOverlay() override;

    void showLayout(const GhostLayoutResult& layout, uint64_t generation) override;
    void hide() override;
    void advanceLayout(double deltaX, const std::wstring& remainingText) override;
    double measureTextWidth(const std::wstring& text, const std::string& fontName, double fontSize) override;

    bool visibleForTest() const { return shown_.load(); }
    HWND windowForTest() const { return window_.load(); }

private:
    struct Renderer;
    void threadMain(HANDLE ready);
    void apply();
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);

    std::thread thread_;
    std::atomic<HWND> window_{nullptr};
    std::atomic<bool> shown_{false};
    std::unique_ptr<Renderer> renderer_;

    std::mutex mutex_;
    std::optional<GhostLayoutResult> wanted_; // empty = hidden
    bool dirty_ = false;
};
