#include "platform/win/monitor/win_input_monitor.h"
#include <wtsapi32.h>
#include <cwchar>

namespace {
constexpr UINT_PTR kWatchdogTimer = 1;
constexpr UINT kWatchdogMs = 2000;
constexpr wchar_t kClassName[] = L"InlineInputMonitor";
std::atomic<WinInputMonitor*> gMonitor{nullptr};
} // namespace

bool hookLooksDead(uint64_t rawKeys, uint64_t hookEvents) { return rawKeys >= 6 && hookEvents == 0; }

bool WinInputMonitor::start() {
    if (thread_.joinable()) return true;
    UniqueHandle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    thread_ = std::thread(&WinInputMonitor::threadMain, this, ready.get());
    WaitForSingleObject(ready.get(), 5000);
    return window_.load() != nullptr;
}

void WinInputMonitor::stop() {
    if (!thread_.joinable()) return;
    if (HWND w = window_.load()) PostMessageW(w, WM_CLOSE, 0, 0);
    thread_.join();
}

void WinInputMonitor::threadMain(HANDLE ready) {
    gMonitor.store(this);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &WinInputMonitor::wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);
    // A hidden top-level window, not a message-only one: those never receive power or settings broadcasts.
    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                             wc.hInstance, nullptr);
    window_.store(w);
    HWINEVENTHOOK fgHook = nullptr, focusHook = nullptr;
    if (w) {
        RAWINPUTDEVICE dev[2] = {};
        dev[0] = {0x01, 0x02, RIDEV_INPUTSINK, w}; // mouse
        dev[1] = {0x01, 0x06, RIDEV_INPUTSINK, w}; // keyboard: only counted, to notice a dropped hook
        RegisterRawInputDevices(dev, 2, sizeof(RAWINPUTDEVICE));
        WTSRegisterSessionNotification(w, NOTIFY_FOR_THIS_SESSION);
        SetTimer(w, kWatchdogTimer, kWatchdogMs, nullptr);
        fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &WinInputMonitor::winEvent, 0,
                                 0, WINEVENT_OUTOFCONTEXT);
        focusHook = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, nullptr, &WinInputMonitor::winEvent, 0, 0,
                                    WINEVENT_OUTOFCONTEXT);
    }
    SetEvent(ready);

    MSG msg;
    while (w && GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);

    if (fgHook) UnhookWinEvent(fgHook);
    if (focusHook) UnhookWinEvent(focusHook);
    window_.store(nullptr);
    gMonitor.store(nullptr);
    UnregisterClassW(kClassName, wc.hInstance);
}

void CALLBACK WinInputMonitor::winEvent(HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD) {
    WinInputMonitor* self = gMonitor.load();
    if (!self) return;
    if (event == EVENT_SYSTEM_FOREGROUND) self->h_.onForegroundChanged();
    else self->h_.onFocusEvent();
}

void WinInputMonitor::onRawInput(HRAWINPUT raw) {
    RAWINPUT in = {};
    UINT size = sizeof(in);
    if (GetRawInputData(raw, RID_INPUT, &in, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
    if (in.header.dwType == RIM_TYPEKEYBOARD) {
        if (in.header.hDevice && !(in.data.keyboard.Flags & RI_KEY_BREAK)) ++rawKeys_;
        return;
    }
    if (in.header.dwType != RIM_TYPEMOUSE) return;
    const USHORT b = in.data.mouse.usButtonFlags;
    if (b == 0) return; // plain movement
    constexpr USHORT kButtons = RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_DOWN |
                                RI_MOUSE_RIGHT_BUTTON_UP | RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_UP;
    if (b & kButtons) h_.onMouseButton();
    else if (b & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) h_.onScroll();
}

void WinInputMonitor::checkHook() {
    const uint64_t hookEvents = h_.hookEventCount();
    const bool dead = hookLooksDead(rawKeys_ - rawKeysSeen_, hookEvents - hookEventsSeen_);
    rawKeysSeen_ = rawKeys_;
    hookEventsSeen_ = hookEvents;
    if (dead) {
        recoveries_.fetch_add(1);
        h_.onHookLost();
    }
}

LRESULT CALLBACK WinInputMonitor::wndProc(HWND w, UINT msg, WPARAM wParam, LPARAM lParam) {
    WinInputMonitor* self = gMonitor.load();
    if (self) {
        switch (msg) {
            case WM_INPUT:
                self->onRawInput(reinterpret_cast<HRAWINPUT>(lParam));
                break; // DefWindowProc must still run to free the packet
            case WM_TIMER:
                if (wParam == kWatchdogTimer) self->checkHook();
                return 0;
            case WM_WTSSESSION_CHANGE:
                if (wParam == WTS_SESSION_UNLOCK || wParam == WTS_CONSOLE_CONNECT || wParam == WTS_REMOTE_CONNECT) {
                    self->h_.onSessionResumed();
                }
                return 0;
            case WM_POWERBROADCAST:
                if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) self->h_.onSessionResumed();
                return TRUE;
            case WM_SETTINGCHANGE:
                if (lParam && std::wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0) {
                    self->h_.onAppearanceChanged();
                }
                return 0;
            case WM_CLOSE:
                WTSUnRegisterSessionNotification(w);
                KillTimer(w, kWatchdogTimer);
                DestroyWindow(w);
                return 0;
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
    }
    return DefWindowProcW(w, msg, wParam, lParam);
}
