#pragma once

#include "platform/win/win_common.h"
#include <atomic>
#include <functional>
#include <thread>

// Decides whether Windows has quietly dropped our keyboard hook: keys keep arriving at the raw input layer but
// the hook has stopped seeing any.
bool hookLooksDead(uint64_t rawKeysSinceLastCheck, uint64_t hookEventsSinceLastCheck);

// Watches everything that can invalidate our view of the text without being a keystroke. Uses raw input rather
// than a mouse hook, so the user's pointer is never slowed down.
class WinInputMonitor {
public:
    struct Handlers {
        std::function<void()> onMouseButton;
        std::function<void()> onScroll;
        std::function<void()> onForegroundChanged;
        std::function<void()> onFocusEvent;
        std::function<void()> onSessionResumed;     // unlock, wake from sleep, remote reconnect
        std::function<void()> onAppearanceChanged;
        std::function<uint64_t()> hookEventCount;
        std::function<void()> onHookLost;
    };

    explicit WinInputMonitor(Handlers handlers) : h_(std::move(handlers)) {}
    ~WinInputMonitor() { stop(); }
    bool start();
    void stop();
    uint32_t hookRecoveries() const { return recoveries_.load(); }

private:
    void threadMain(HANDLE ready);
    void onRawInput(HRAWINPUT raw);
    void checkHook();
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    static void CALLBACK winEvent(HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD);

    const Handlers h_;
    std::thread thread_;
    std::atomic<HWND> window_{nullptr};
    std::atomic<uint32_t> recoveries_{0};
    uint64_t rawKeys_ = 0, rawKeysSeen_ = 0, hookEventsSeen_ = 0;
};
