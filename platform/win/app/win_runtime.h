#pragma once

#include "platform/platform_runtime.h"
#include "platform/win/focus/win_field_monitor.h"
#include "platform/win/hook/win_keyboard_hook.h"
#include "platform/win/hotkey/win_hotkeys.h"
#include "platform/win/inject/win_injector.h"
#include "platform/win/monitor/win_input_monitor.h"

class WinRuntime final : public PlatformRuntime {
public:
    WinRuntime();
    ~WinRuntime() override;

    TypingEngine& engine() override { return engine_; }
    bool start() override;
    void stop() override;
    bool hookRunning() const override { return hook_.isRunning(); }

    uint32_t registerHotkey(KeyCode key, ModifierFlags mods, std::function<void()> callback) override;
    void unregisterHotkey(uint32_t id) override;
    std::string selectedText() override;
    bool replaceSelection(const std::string& text) override;
    void setOwnFieldInspector(std::function<bool(OwnField&)> fn) override;

    WinKeyboardHook& hook() { return hook_; }
    WinFieldMonitor& field() { return field_; }
    WinInputMonitor& monitor() { return monitor_; }

private:
    EnginePorts makePorts();
    std::function<bool(OwnField&)> ownField_;
    std::mutex ownFieldMutex_;
    bool started_ = false;

    WinInjector injector_;
    WinFieldMonitor field_;
    TypingEngine engine_;
    WinHotkeys hotkeys_;
    WinKeyboardHook hook_;
    WinInputMonitor monitor_;
};
