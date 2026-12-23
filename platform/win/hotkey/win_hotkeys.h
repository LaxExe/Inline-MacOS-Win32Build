#pragma once

#include "core/config/keycode.h"
#include "platform/win/win_common.h"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

// Global shortcuts. Windows delivers WM_HOTKEY to the thread that registered it, so registration and callbacks
// both live on one private thread. Mod::Cmd and Mod::Control both mean Ctrl here; the Windows key is reserved
// for the shell (Ctrl+Alt+Shift+Win combinations launch Office apps).
class WinHotkeys {
public:
    WinHotkeys();
    ~WinHotkeys();

    // Returns 0 if another program already owns the combination.
    uint32_t add(KeyCode key, ModifierFlags mods, std::function<void()> callback);
    void remove(uint32_t id);
    // Hook thread: is this key press one of ours?
    bool matches(UINT vk, ModifierFlags mods) const;

private:
    struct Slot { std::atomic<uint32_t> combo{0}; };
    static uint32_t comboOf(UINT vk, ModifierFlags mods);
    void threadMain(HANDLE ready);
    void runOnThread(const std::function<void()>& fn);

    std::thread thread_;
    DWORD threadId_ = 0;
    std::mutex mutex_;
    std::map<uint32_t, std::function<void()>> callbacks_;
    static constexpr size_t kMaxHotkeys = 16;
    Slot slots_[kMaxHotkeys];
};
