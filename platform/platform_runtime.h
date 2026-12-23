#pragma once

#include "core/engine/typing_engine.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

// What the UI needs from a platform. One implementation per OS; the UI never includes OS headers.
class PlatformRuntime {
public:
    static std::unique_ptr<PlatformRuntime> create();
    virtual ~PlatformRuntime() = default;

    virtual TypingEngine& engine() = 0;
    virtual bool start() = 0; // installs the keyboard hook
    virtual void stop() = 0;
    virtual bool hookRunning() const = 0;
    virtual void housekeeping() {} // called about once a second from the UI thread

    virtual uint32_t registerHotkey(KeyCode key, ModifierFlags mods, std::function<void()> callback) = 0;
    virtual void unregisterHotkey(uint32_t id) = 0;

    virtual std::string selectedText() = 0; // may block briefly: call from a worker thread
    virtual bool replaceSelection(const std::string& text) = 0;

    // The app the user is working in, even while Inline's own menu or window is open.
    struct App { std::string id, name; };
    virtual App currentApp() = 0;

    struct PredictorInfo {
        bool modelAvailable = false;
        bool helperRunning = false;
        bool circuitTripped = false;
        bool lowPower = false;
        int64_t latencyMs = 0;
    };
    virtual PredictorInfo predictorInfo() { return {}; }
    virtual void shutdownPredictor() {}

    // The focused text field inside Inline's own windows, answered by the UI toolkit.
    struct OwnField { bool isPassword = false; bool known = false; std::wstring textBefore; };
    virtual void setOwnFieldInspector(std::function<bool(OwnField&)>) {}

    std::function<void()> onAppearanceChanged; // set before start()
    std::function<void()> onReopenRequested;
};
