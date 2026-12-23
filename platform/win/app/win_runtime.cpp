#include "platform/win/app/win_runtime.h"
#include "core/reliability/privacy_logger.h"
#include "core/text/utf.h"
#include "platform/win/system/win_system.h"
#include <mmsystem.h>

std::unique_ptr<PlatformRuntime> PlatformRuntime::create() { return std::make_unique<WinRuntime>(); }

EnginePorts WinRuntime::makePorts() {
    EnginePorts p;
    p.injector = &injector_;
    p.guard = &field_;
    p.caretContext = &field_;
    p.caretTracker = &caret_;
    p.overlay = &overlay_;
    p.predictor = &predictor_;
    p.runOnInputThread = [this](std::function<void()> fn) { hook_.post(std::move(fn)); };
    p.onWorkerThreadStart = [](bool interactive) {
        SetThreadPriority(GetCurrentThread(), interactive ? THREAD_PRIORITY_ABOVE_NORMAL : THREAD_PRIORITY_NORMAL);
    };
    return p;
}

WinRuntime::WinRuntime()
    : field_({[this]() { return engine_.charsSinceJump(); },
              [this]() { engine_.notifyCaretJump(CaretJump::Focus); },
              [this](WinFieldMonitor::SelfField& out) {
                  std::function<bool(OwnField&)> fn;
                  {
                      std::lock_guard<std::mutex> lock(ownFieldMutex_);
                      fn = ownField_;
                  }
                  OwnField f;
                  if (!fn || !fn(f)) return false;
                  out = {f.isPassword, f.known, std::move(f.textBefore)};
                  return true;
              }}),
      engine_(makePorts(), EngineOptions{/*strictCaret=*/true}),
      hook_(injector_, {[this](const KeyEvent& ev) { return engine_.onKey(ev, true); },
                        [this](UINT vk, ModifierFlags mods) { return hotkeys_.matches(vk, mods); },
                        [this]() { engine_.notifyCaretJump(CaretJump::Untracked); }}),
      monitor_({[this]() { engine_.notifyCaretJump(CaretJump::Click); },
                [this]() { engine_.dismissGhost(); },
                [this]() { field_.onForegroundChanged(); rememberForegroundApp(); },
                [this]() { field_.onFocusEvent(); },
                [this]() {
                    // Windows can drop low-level hooks across sleep, lock and remote sessions.
                    PrivacyLogger::instance().logEvent("SessionResumed", 0, 0);
                    hook_.reinstall();
                },
                [this]() { if (onAppearanceChanged) onAppearanceChanged(); },
                [this]() { return hook_.eventCount(); },
                [this]() {
                    PrivacyLogger::instance().logEvent("HookRecovered", 0, 0);
                    hook_.reinstall();
                }}) {}

WinRuntime::~WinRuntime() { stop(); }

void WinRuntime::housekeeping() {
    // Ghost text waits a few milliseconds at a time for apps to catch up, which needs a finer timer than the
    // default 15.6 ms. Only ask for it while the feature is on.
    bool ghost;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        ghost = sharedConfig.masterEnabled && sharedConfig.ghostTextEnabled;
    }
    if (ghost != fineTimer_) {
        fineTimer_ = ghost;
        ghost ? timeBeginPeriod(1) : timeEndPeriod(1);
    }
    setKeyboardHookHealthy(hook_.isRunning());
}

bool WinRuntime::start() {
    if (started_) return hook_.isRunning();
    started_ = true;
    engine_.start();
    field_.start();
    monitor_.start();
    const bool ok = hook_.start();
    setKeyboardHookHealthy(ok);
    PrivacyLogger::instance().logEvent("KeyboardHookInstalled", 0, ok ? 0 : static_cast<int>(GetLastError()));
    field_.onForegroundChanged();
    rememberForegroundApp();
    return ok;
}

void WinRuntime::stop() {
    if (!started_) return;
    started_ = false;
    hook_.stop(); // first: no more keys can reach the engine after this
    setKeyboardHookHealthy(false);
    monitor_.stop();
    predictor_.cancel(); // so the engine does not wait for a model that is still loading
    engine_.stop();
    field_.stop();
    predictor_.shutdownHelper();
}

uint32_t WinRuntime::registerHotkey(KeyCode key, ModifierFlags mods, std::function<void()> callback) {
    return hotkeys_.add(key, mods, std::move(callback));
}
void WinRuntime::unregisterHotkey(uint32_t id) { hotkeys_.remove(id); }

void WinRuntime::rememberForegroundApp() {
    const HWND fg = GetForegroundWindow();
    wchar_t cls[64] = {};
    GetClassNameW(fg, cls, 64);
    const std::wstring name = cls;
    if (name == L"Shell_TrayWnd" || name == L"NotifyIconOverflowWindow" || name == L"TopLevelWindowForOverflowXamlIsland") return;
    AppIdentity app = identifyWindow(fg);
    if (app.exe.empty() || app.pid == GetCurrentProcessId()) return;
    std::lock_guard<std::mutex> lock(lastAppMutex_);
    lastApp_ = std::move(app);
}

PlatformRuntime::App WinRuntime::currentApp() {
    AppIdentity app;
    {
        std::lock_guard<std::mutex> lock(lastAppMutex_);
        app = lastApp_;
    }
    InstalledAppInfo info;
    if (app.exe.empty() || !resolveAppBundleInfo(app.path, info)) return {};
    return {info.bundleId, info.displayName};
}

PlatformRuntime::PredictorInfo WinRuntime::predictorInfo() {
    return {predictor_.isModelAvailable(), predictor_.isHelperRunning(), predictor_.isCircuitTripped(),
            currentPowerState().saver, predictor_.lastLatencyMs()};
}

std::string WinRuntime::selectedText() { return getSelectedTextFromFrontmostApp(); }

bool WinRuntime::replaceSelection(const std::string& text) {
    if (!waitForModifiersReleased(1500)) return false; // the shortcut that got us here is still held
    InjectionOp op;
    op.type = InjectionOp::TYPE_TEXT;
    op.text = utf8ToWide(text);
    hook_.post([this, op]() {
        injector_.executeImmediate(op);
        engine_.notifyCaretJump(CaretJump::Untracked);
    });
    return true;
}

void WinRuntime::setOwnFieldInspector(std::function<bool(OwnField&)> fn) {
    std::lock_guard<std::mutex> lock(ownFieldMutex_);
    ownField_ = std::move(fn);
}
