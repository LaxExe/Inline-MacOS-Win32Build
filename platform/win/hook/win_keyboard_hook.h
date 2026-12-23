#pragma once

#include "core/engine/key_event.h"
#include "platform/win/inject/win_injector.h"
#include "platform/win/win_common.h"
#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

// Low-level keyboard hook on its own time-critical thread.
//
// Windows waits for this callback before delivering each key to any app, and silently removes a hook that is too
// slow, so nothing here blocks: no disk, no cross-process calls, no UI thread.
class WinKeyboardHook {
public:
    struct Handlers {
        std::function<bool(const KeyEvent&)> onKey;     // true = swallow the key
        std::function<bool(UINT vk, ModifierFlags)> isOwnHotkey; // our own global shortcuts are not typing
        std::function<void()> onUntrackedInput;         // text changed behind our back
    };

    WinKeyboardHook(WinInjector& injector, Handlers handlers);
    ~WinKeyboardHook();

    bool start(); // returns once the hook is installed (or failed to install)
    void stop();
    bool isRunning() const { return installed_.load(std::memory_order_acquire); }

    void post(std::function<void()> fn); // runs fn on the hook thread, outside the hook callback
    void reinstall();                    // recover from Windows having dropped the hook
    void removeForTest();                // imitates Windows dropping it

    uint64_t eventCount() const { return events_.load(std::memory_order_relaxed); }
    int64_t worstCallbackUs() const { return worstUs_.load(std::memory_order_relaxed); }

private:
    static LRESULT CALLBACK proc(int code, WPARAM wParam, LPARAM lParam);
    bool handle(WPARAM wParam, const KBDLLHOOKSTRUCT& kb);
    void threadMain(HANDLE ready);
    bool install();

    WinInjector& injector_;
    const Handlers handlers_;
    std::thread thread_;
    std::atomic<DWORD> threadId_{0};
    std::atomic<bool> installed_{false};
    std::atomic<uint64_t> events_{0};
    std::atomic<int64_t> worstUs_{0};
    HHOOK hook_ = nullptr;

    // Hook thread only.
    bool inHandler_ = false;
    std::array<DWORD, 256> downSince_{};
    std::array<bool, 256> swallowUp_{};

    std::mutex postMutex_;
    std::deque<std::function<void()>> posted_;
};
