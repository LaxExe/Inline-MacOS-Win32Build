#pragma once

#include "platform/platform_runtime.h"
#include "platform/win/caret/win_caret_tracker.h"
#include "platform/win/focus/win_field_monitor.h"
#include "platform/win/ghost/win_ghost_overlay.h"
#include "platform/win/hook/win_keyboard_hook.h"
#include "platform/win/hotkey/win_hotkeys.h"
#include "platform/win/inject/win_injector.h"
#include "platform/win/monitor/win_input_monitor.h"
#include "platform/win/predict/win_predictor_client.h"

class WinRuntime final : public PlatformRuntime {
public:
    WinRuntime();
    ~WinRuntime() override;

    TypingEngine& engine() override { return engine_; }
    bool start() override;
    void stop() override;
    bool hookRunning() const override { return hook_.isRunning(); }
    void housekeeping() override;

    uint32_t registerHotkey(KeyCode key, ModifierFlags mods, std::function<void()> callback) override;
    void unregisterHotkey(uint32_t id) override;
    std::string selectedText() override;
    bool replaceSelection(const std::string& text) override;
    PredictorInfo predictorInfo() override;
    App currentApp() override;
    void shutdownPredictor() override { predictor_.shutdownHelper(); }
    void setOwnFieldInspector(std::function<bool(OwnField&)> fn) override;

    WinKeyboardHook& hook() { return hook_; }
    WinFieldMonitor& field() { return field_; }
    WinInputMonitor& monitor() { return monitor_; }
    WinGhostOverlay& overlay() { return overlay_; }
    WinPredictorClient& predictor() { return predictor_; }

private:
    EnginePorts makePorts();
    std::function<bool(OwnField&)> ownField_;
    std::mutex ownFieldMutex_;
    std::mutex lastAppMutex_;
    AppIdentity lastApp_; // last foreground app that is neither Inline nor the taskbar
    void rememberForegroundApp();
    bool started_ = false;
    bool fineTimer_ = false;

    WinInjector injector_;
    WinFieldMonitor field_;
    WinCaretTracker caret_;
    WinGhostOverlay overlay_;
    WinPredictorClient predictor_;
    TypingEngine engine_;
    WinHotkeys hotkeys_;
    WinKeyboardHook hook_;
    WinInputMonitor monitor_;
};
