#include "platform/platform_runtime.h"
#include "platform/mac/caret/mac_caret_tracker.h"
#include "platform/mac/focus/mac_caret_context.h"
#include "platform/mac/ghost/ghost_overlay.h"
#include "platform/mac/hook/mac_keyboard_hook.h"
#include "platform/mac/hotkey/global_hotkey.h"
#include "platform/mac/inject/mac_injector.h"
#include "platform/mac/permissions.h"
#include "platform/mac/power/power_monitor.h"
#include "platform/mac/predict/predictor_client.h"
#include <Carbon/Carbon.h>
#include <pthread/qos.h>

namespace {

wchar_t keyCodeToChar(int64_t keycode, bool shift, bool caps) {
    const bool upper = shift ^ caps;
    struct Key { int64_t code; wchar_t plain, shifted; bool letter; };
    static const Key kKeys[] = {
        {kVK_ANSI_A, L'a', L'A', true}, {kVK_ANSI_B, L'b', L'B', true}, {kVK_ANSI_C, L'c', L'C', true},
        {kVK_ANSI_D, L'd', L'D', true}, {kVK_ANSI_E, L'e', L'E', true}, {kVK_ANSI_F, L'f', L'F', true},
        {kVK_ANSI_G, L'g', L'G', true}, {kVK_ANSI_H, L'h', L'H', true}, {kVK_ANSI_I, L'i', L'I', true},
        {kVK_ANSI_J, L'j', L'J', true}, {kVK_ANSI_K, L'k', L'K', true}, {kVK_ANSI_L, L'l', L'L', true},
        {kVK_ANSI_M, L'm', L'M', true}, {kVK_ANSI_N, L'n', L'N', true}, {kVK_ANSI_O, L'o', L'O', true},
        {kVK_ANSI_P, L'p', L'P', true}, {kVK_ANSI_Q, L'q', L'Q', true}, {kVK_ANSI_R, L'r', L'R', true},
        {kVK_ANSI_S, L's', L'S', true}, {kVK_ANSI_T, L't', L'T', true}, {kVK_ANSI_U, L'u', L'U', true},
        {kVK_ANSI_V, L'v', L'V', true}, {kVK_ANSI_W, L'w', L'W', true}, {kVK_ANSI_X, L'x', L'X', true},
        {kVK_ANSI_Y, L'y', L'Y', true}, {kVK_ANSI_Z, L'z', L'Z', true},
        {kVK_ANSI_0, L'0', L')', false}, {kVK_ANSI_1, L'1', L'!', false}, {kVK_ANSI_2, L'2', L'@', false},
        {kVK_ANSI_3, L'3', L'#', false}, {kVK_ANSI_4, L'4', L'$', false}, {kVK_ANSI_5, L'5', L'%', false},
        {kVK_ANSI_6, L'6', L'^', false}, {kVK_ANSI_7, L'7', L'&', false}, {kVK_ANSI_8, L'8', L'*', false},
        {kVK_ANSI_9, L'9', L'(', false}, {kVK_Space, L' ', L' ', false},
        {kVK_ANSI_Quote, L'\'', L'"', false}, {kVK_ANSI_Period, L'.', L'>', false}, {kVK_ANSI_Comma, L',', L'<', false},
        {kVK_ANSI_Minus, L'-', L'_', false}, {kVK_ANSI_Equal, L'=', L'+', false}, {kVK_ANSI_Semicolon, L';', L':', false},
        {kVK_ANSI_Slash, L'/', L'?', false}, {kVK_ANSI_Backslash, L'\\', L'|', false},
        {kVK_ANSI_LeftBracket, L'[', L'{', false}, {kVK_ANSI_RightBracket, L']', L'}', false},
        {kVK_ANSI_Grave, L'`', L'~', false}};
    for (const Key& k : kKeys) {
        if (k.code == keycode) return (k.letter ? upper : shift) ? k.shifted : k.plain;
    }
    return L'\0';
}

KeyCode keyCodeFromMac(int64_t code) {
    switch (code) {
        case kVK_LeftArrow: return KeyCode::LeftArrow;
        case kVK_RightArrow: return KeyCode::RightArrow;
        case kVK_UpArrow: return KeyCode::UpArrow;
        case kVK_DownArrow: return KeyCode::DownArrow;
        case kVK_Escape: return KeyCode::Escape;
        case kVK_Home: return KeyCode::Home;
        case kVK_End: return KeyCode::End;
        case kVK_PageUp: return KeyCode::PageUp;
        case kVK_PageDown: return KeyCode::PageDown;
        case kVK_Delete: return KeyCode::Backspace;
        case kVK_Return: case kVK_ANSI_KeypadEnter: return KeyCode::Return;
        case kVK_Tab: return KeyCode::Tab;
        case kVK_Space: return KeyCode::Space;
        default: return KeyCode::Unknown;
    }
}

KeyEvent translate(const RawKeyEvent& raw) {
    KeyEvent ev;
    const bool shift = (raw.flags & kCGEventFlagMaskShift) != 0;
    ev.key = keyCodeFromMac(raw.keyCode);
    ev.ch = keyCodeToChar(raw.keyCode, shift, (raw.flags & kCGEventFlagMaskAlphaShift) != 0);
    ev.mods = (shift ? Mod::Shift : 0u) | ((raw.flags & kCGEventFlagMaskControl) ? Mod::Control : 0u) |
              ((raw.flags & kCGEventFlagMaskAlternate) ? Mod::Option : 0u) |
              ((raw.flags & kCGEventFlagMaskCommand) ? Mod::Cmd : 0u);
    ev.isAutorepeat = raw.isAutorepeat;
    ev.isShortcut = (ev.mods & (Mod::Cmd | Mod::Control)) != 0 ||
                    ((ev.mods & Mod::Option) != 0 && ev.key == KeyCode::Backspace); // deletes a whole word
    // Option types symbols and starts accents ("Option+E, E" is one letter), which the table above cannot know.
    ev.isUntracked = !ev.isShortcut && (ev.mods & Mod::Option) != 0 && ev.ch != L'\0';
    return ev;
}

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
    MacRuntime() : context_([this]() { return engine_.charsSinceJump(); }), engine_(makePorts(), EngineOptions{/*strictCaret=*/true}) {}
    ~MacRuntime() override { stop(); }

    TypingEngine& engine() override { return engine_; }
    bool start() override {
        if (started_) return true;
        started_ = true;
        registerAppearanceNotifications([this]() { if (onAppearanceChanged) onAppearanceChanged(); });
        registerAppReopenCallback([this]() { if (onReopenRequested) onReopenRequested(); });
        context_.start();
        registerPassiveMonitors({[this]() { engine_.notifyCaretJump(CaretJump::Click); },
                                 [this]() { engine_.dismissGhost(); },
                                 [this]() { engine_.notifyCaretJump(CaretJump::Focus); }});
        engine_.notifyCaretJump(CaretJump::Focus);
        engine_.start();
        injector_.start();
        hook_.setKeyFilterCallback([this](const RawKeyEvent& raw, bool active) {
            return raw.type == kCGEventKeyDown && engine_.onKey(translate(raw), active);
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
