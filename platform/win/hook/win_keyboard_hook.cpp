#include "platform/win/hook/win_keyboard_hook.h"
#include "platform/win/hook/key_translator.h"
#include <chrono>

namespace {
constexpr UINT kMsgRunPosted = WM_APP + 1;
constexpr UINT kMsgReinstall = WM_APP + 2;
constexpr UINT kMsgRemove = WM_APP + 3;
constexpr DWORD kRepeatWindowMs = 1100; // slowest keyboard repeat delay Windows offers is one second

std::atomic<WinKeyboardHook*> gHook{nullptr}; // the callback has no context pointer

bool isDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
} // namespace

WinKeyboardHook::WinKeyboardHook(WinInjector& injector, Handlers handlers)
    : injector_(injector), handlers_(std::move(handlers)) {}

WinKeyboardHook::~WinKeyboardHook() { stop(); }

bool WinKeyboardHook::start() {
    if (thread_.joinable()) return isRunning();
    UniqueHandle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    thread_ = std::thread(&WinKeyboardHook::threadMain, this, ready.get());
    WaitForSingleObject(ready.get(), 5000);
    return isRunning();
}

void WinKeyboardHook::stop() {
    if (!thread_.joinable()) return;
    PostThreadMessageW(threadId_.load(), WM_QUIT, 0, 0);
    thread_.join();
}

void WinKeyboardHook::post(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(postMutex_);
        posted_.push_back(std::move(fn));
    }
    PostThreadMessageW(threadId_.load(), kMsgRunPosted, 0, 0);
}

void WinKeyboardHook::reinstall() { PostThreadMessageW(threadId_.load(), kMsgReinstall, 0, 0); }
void WinKeyboardHook::removeForTest() { PostThreadMessageW(threadId_.load(), kMsgRemove, 0, 0); }

bool WinKeyboardHook::install() {
    if (hook_) UnhookWindowsHookEx(hook_);
    hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, &WinKeyboardHook::proc, GetModuleHandleW(nullptr), 0);
    downSince_.fill(0);
    swallowUp_.fill(false);
    installed_.store(hook_ != nullptr, std::memory_order_release);
    return hook_ != nullptr;
}

void WinKeyboardHook::threadMain(HANDLE ready) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // creates the queue before anyone posts to it
    threadId_.store(GetCurrentThreadId());
    gHook.store(this, std::memory_order_release);
    install();
    SetEvent(ready);

    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == kMsgReinstall) {
            install();
            if (handlers_.onUntrackedInput) handlers_.onUntrackedInput();
        } else if (msg.message == kMsgRemove) {
            if (hook_) UnhookWindowsHookEx(std::exchange(hook_, nullptr));
            installed_.store(false);
        } else if (msg.message == kMsgRunPosted) {
            for (;;) {
                std::function<void()> fn;
                {
                    std::lock_guard<std::mutex> lock(postMutex_);
                    if (posted_.empty()) break;
                    fn = std::move(posted_.front());
                    posted_.pop_front();
                }
                injector_.setTriggerKey({});
                inHandler_ = true;
                try { fn(); } catch (...) {}
                inHandler_ = false;
            }
        }
    }
    if (hook_) UnhookWindowsHookEx(std::exchange(hook_, nullptr));
    installed_.store(false, std::memory_order_release);
    gHook.store(nullptr, std::memory_order_release);
}

LRESULT CALLBACK WinKeyboardHook::proc(int code, WPARAM wParam, LPARAM lParam) {
    WinKeyboardHook* self = gHook.load(std::memory_order_acquire);
    if (code == HC_ACTION && self) {
        const auto& kb = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (kb.dwExtraInfo != kInlineInputTag && self->handle(wParam, kb)) return 1;
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

bool WinKeyboardHook::handle(WPARAM wParam, const KBDLLHOOKSTRUCT& kb) {
    events_.fetch_add(1, std::memory_order_relaxed);
    const UINT vk = kb.vkCode & 0xFF;

    if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
        downSince_[vk] = 0;
        return std::exchange(swallowUp_[vk], false); // the app never saw the press, so it must not see the release
    }
    if (isModifierVk(vk)) return false;

    // While we inject, Windows may deliver another program's synthetic key to this same thread. The engine is
    // mid-edit, so let it pass and treat the caret as unknown.
    if (inHandler_) {
        if (handlers_.onUntrackedInput) handlers_.onUntrackedInput();
        return false;
    }

    ModifierState mods;
    mods.shift = isDown(VK_SHIFT);
    mods.ctrl = isDown(VK_CONTROL);
    mods.alt = isDown(VK_MENU) || (kb.flags & LLKHF_ALTDOWN) != 0;
    mods.win = isDown(VK_LWIN) || isDown(VK_RWIN);
    mods.caps = (GetKeyState(VK_CAPITAL) & 1) != 0;

    const HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
    KeyEvent ev = translateKey(vk, kb.scanCode, mods, layout);
    const DWORD now = kb.time ? kb.time : 1;
    ev.isAutorepeat = downSince_[vk] != 0 && now - downSince_[vk] < kRepeatWindowMs;
    downSince_[vk] = now;

    if (handlers_.isOwnHotkey && handlers_.isOwnHotkey(vk, ev.mods)) return false;

    injector_.setTriggerKey({static_cast<WORD>(vk), static_cast<WORD>(kb.scanCode), (kb.flags & LLKHF_EXTENDED) != 0});

    const auto t0 = std::chrono::steady_clock::now();
    bool swallow = false;
    inHandler_ = true;
    try {
        swallow = handlers_.onKey(ev);
    } catch (...) { // an exception must never unwind into Windows
        swallow = false;
    }
    inHandler_ = false;
    injector_.keyHandled();
    const int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    if (us > worstUs_.load(std::memory_order_relaxed)) worstUs_.store(us, std::memory_order_relaxed);

    // If the key was replayed inside the edit, the user's own release belongs to that press and must get through.
    swallowUp_[vk] = swallow && !injector_.triggerReplayed();
    return swallow;
}
