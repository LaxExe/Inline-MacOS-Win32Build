#include "platform/platform_runtime.h"
#include "platform/mac/caret/mac_caret_tracker.h"
#include "platform/mac/focus/mac_caret_context.h"
#include "platform/mac/ghost/ghost_overlay.h"
#include "platform/mac/hook/key_translator.h"
#include "platform/mac/hook/mac_keyboard_hook.h"
#include "platform/mac/hotkey/global_hotkey.h"
#include "platform/mac/inject/mac_injector.h"
#include "platform/mac/permissions.h"
#include "platform/mac/power/power_monitor.h"
#include "platform/mac/predict/predictor_client.h"
#include <Carbon/Carbon.h>
#include <malloc/malloc.h>
#include <pthread/qos.h>

namespace {

class MacFocusGuard final : public IFocusGuard {
public:
    FieldSafety fieldSafety() override { return IsSecureEventInputEnabled() ? FieldSafety::Secure : FieldSafety::Safe; }
    bool isAppExcluded(const std::vector<std::string>& apps) override { return isFrontmostAppExcluded(apps); }
};

class MacGhostOverlay final : public IGhostOverlay {
public:
    void showLayout(const GhostLayoutResult& l, uint64_t g) override { overlay_.showLayout(l, g); }
    void hide() override { overlay_.hide(); }
    void advanceLayout(double dx, const std::wstring& rest) override { overlay_.advanceLayout(dx, rest); }
    double measureTextWidth(const std::wstring& t, const std::string& f, double s) override {
        return GhostOverlay::measureTextWidth(t, f, s);
    }
private:
    GhostOverlay overlay_;
};

class MacPhrasePredictor final : public IPhrasePredictor {
public:
    PredictionResult predict(uint64_t g, const std::wstring& ctx, const std::wstring& partial, int maxWords) override {
        return client.predict(g, ctx, partial, maxWords);
    }
    bool isReady() const override {
        return PowerMonitor::currentEngineMode() == EngineMode::Full && !client.isCircuitTripped();
    }
    PredictorClient client;
};

class MacRuntime final : public PlatformRuntime {
public:
    MacRuntime() : context_([this]() { return engine_.charsSinceJump(); }, [this]() { engine_.notifyCaretJump(CaretJump::Focus); }), engine_(makePorts(), EngineOptions{/*strictCaret=*/true}) {}
    ~MacRuntime() override { stop(); }

    TypingEngine& engine() override { return engine_; }
    bool start() override {
        if (started_) return true;
        started_ = true;
        registerAppearanceNotifications([this]() { if (onAppearanceChanged) onAppearanceChanged(); });
        registerAppReopenCallback([this]() { if (onReopenRequested) onReopenRequested(); });
        startKeyboardLayoutTracking();
        malloc_zone_pressure_relief(nullptr, 0); // building the dictionary index frees a lot; give it back to macOS
        context_.start();
        registerPassiveMonitors({[this]() { engine_.notifyCaretJump(CaretJump::Click); },
                                 [this]() { engine_.dismissGhost(); },
                                 [this]() {
                                     context_.watchFrontmostApp();
                                     engine_.notifyCaretJump(CaretJump::Focus);
                                 }});
        context_.watchFrontmostApp();
        engine_.notifyCaretJump(CaretJump::Focus);
        engine_.start();
        injector_.start();
        hook_.setKeyFilterCallback([this](const RawKeyEvent& raw, bool active) {
            if (raw.type != kCGEventKeyDown) return false;
            injector_.noteKey(raw.timestampNs);
            return engine_.onKey(translateMacKey(raw), active);
        });
        return hook_.start();
    }
    void stop() override {
        if (!started_) return;
        started_ = false;
        registerPassiveMonitors({});
        hook_.stop();
        engine_.stop();
        injector_.stop();
        context_.stop();
        predictor_.client.shutdownHelper();
    }
    bool hookRunning() const override { return hook_.isRunning(); }
    void housekeeping() override {
        // Upgrade from the listen-only tap as soon as the user grants Accessibility.
        if (isLiveEventTapAttached() && !hook_.isActiveTap() && checkAccessibilityPermission(false)) {
            hook_.stop();
            hook_.start();
        }
    }
    uint32_t registerHotkey(KeyCode key, ModifierFlags mods, std::function<void()> cb) override {
        return GlobalHotkeyManager::instance().registerHotkey(key, mods, std::move(cb));
    }
    void unregisterHotkey(uint32_t id) override { GlobalHotkeyManager::instance().unregisterHotkey(id); }
    std::string selectedText() override { return getSelectedTextFromFrontmostApp(); }
    bool replaceSelection(const std::string& text) override { return replaceSelectedTextInFrontmostApp(text); }
    void setOwnFieldInspector(std::function<bool(OwnField&)> fn) override { context_.setOwnFieldInspector(std::move(fn)); }
    App currentApp() override {
        App app;
        lastOtherApp(app.id, app.name);
        return app;
    }
    PredictorInfo predictorInfo() override {
        const auto& c = predictor_.client;
        return {c.isModelAvailable(), c.isHelperRunning(), c.isCircuitTripped(), PowerMonitor::isLowPowerModeEnabled(),
                c.lastLatencyMs()};
    }
    void shutdownPredictor() override { predictor_.client.shutdownHelper(); }

private:
    EnginePorts makePorts() {
        EnginePorts p;
        p.injector = &injector_;
        p.guard = &guard_;
        p.caretContext = &context_;
        p.caretTracker = &caret_;
        p.overlay = &overlay_;
        p.predictor = &predictor_;
        p.onWorkerThreadStart = [](bool interactive) {
            pthread_set_qos_class_self_np(interactive ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_USER_INITIATED, 0);
        };
        return p;
    }
    bool started_ = false;
    MacInjector injector_;
    MacFocusGuard guard_;
    MacCaretContext context_;
    MacCaretTracker caret_;
    MacGhostOverlay overlay_;
    MacPhrasePredictor predictor_;
    TypingEngine engine_;
    MacKeyboardHook hook_;
};

} // namespace

std::unique_ptr<PlatformRuntime> PlatformRuntime::create() { return std::make_unique<MacRuntime>(); }
