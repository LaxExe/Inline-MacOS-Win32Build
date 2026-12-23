#include "platform/win/hotkey/win_hotkeys.h"
#include "platform/win/hook/key_translator.h"

namespace {
constexpr UINT kMsgRun = WM_APP + 1;
struct Job { const std::function<void()>* fn; HANDLE done; };
} // namespace

WinHotkeys::WinHotkeys() {
    UniqueHandle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    thread_ = std::thread(&WinHotkeys::threadMain, this, ready.get());
    WaitForSingleObject(ready.get(), 5000);
}

WinHotkeys::~WinHotkeys() {
    PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
    if (thread_.joinable()) thread_.join();
}

uint32_t WinHotkeys::comboOf(UINT vk, ModifierFlags mods) {
    const bool ctrl = (mods & (Mod::Control | Mod::Cmd)) != 0;
    return (vk << 8) | (ctrl ? 1u : 0u) | ((mods & Mod::Option) ? 2u : 0u) | ((mods & Mod::Shift) ? 4u : 0u);
}

bool WinHotkeys::matches(UINT vk, ModifierFlags mods) const {
    const uint32_t combo = comboOf(vk, mods);
    for (const Slot& s : slots_) {
        if (s.combo.load(std::memory_order_relaxed) == combo) return true;
    }
    return false;
}

void WinHotkeys::runOnThread(const std::function<void()>& fn) {
    if (GetCurrentThreadId() == threadId_) { fn(); return; }
    UniqueHandle done(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Job job{&fn, done.get()};
    if (PostThreadMessageW(threadId_, kMsgRun, 0, reinterpret_cast<LPARAM>(&job))) WaitForSingleObject(done.get(), INFINITE);
}

uint32_t WinHotkeys::add(KeyCode key, ModifierFlags mods, std::function<void()> callback) {
    const UINT vk = vkFromKeyCode(key);
    if (vk == 0) return 0;
    uint32_t id = 0;
    runOnThread([&]() {
        for (uint32_t i = 0; i < kMaxHotkeys; ++i) {
            if (slots_[i].combo.load() != 0) continue;
            UINT m = MOD_NOREPEAT;
            if (mods & (Mod::Control | Mod::Cmd)) m |= MOD_CONTROL;
            if (mods & Mod::Option) m |= MOD_ALT;
            if (mods & Mod::Shift) m |= MOD_SHIFT;
            if (!RegisterHotKey(nullptr, static_cast<int>(i + 1), m, vk)) return;
            std::lock_guard<std::mutex> lock(mutex_);
            callbacks_[i + 1] = std::move(callback);
            slots_[i].combo.store(comboOf(vk, mods));
            id = i + 1;
            return;
        }
    });
    return id;
}

void WinHotkeys::remove(uint32_t id) {
    if (id == 0 || id > kMaxHotkeys) return;
    runOnThread([&]() {
        UnregisterHotKey(nullptr, static_cast<int>(id));
        std::lock_guard<std::mutex> lock(mutex_);
        callbacks_.erase(id);
        slots_[id - 1].combo.store(0);
    });
}

void WinHotkeys::threadMain(HANDLE ready) {
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    threadId_ = GetCurrentThreadId();
    SetEvent(ready);
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == kMsgRun) {
            const Job* job = reinterpret_cast<const Job*>(msg.lParam);
            (*job->fn)();
            SetEvent(job->done);
        } else if (msg.message == WM_HOTKEY) {
            std::function<void()> cb;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                const auto it = callbacks_.find(static_cast<uint32_t>(msg.wParam));
                if (it != callbacks_.end()) cb = it->second;
            }
            if (cb) cb();
        }
    }
    for (uint32_t i = 0; i < kMaxHotkeys; ++i) {
        if (slots_[i].combo.load()) UnregisterHotKey(nullptr, static_cast<int>(i + 1));
    }
}
