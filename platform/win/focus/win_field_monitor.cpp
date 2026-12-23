#include "platform/win/focus/win_field_monitor.h"
#include "platform/win/focus/uia_text.h"
#include <algorithm>

namespace {
constexpr int kTailChars = 200;
constexpr DWORD kSettleMs = 12;    // let the app act on the click or key that woke us
constexpr DWORD kConfirmMs = 70;   // second look, for apps that update their accessibility tree late
constexpr DWORD kUiaTimeoutMs = 400;

// Classic controls can be recognised without asking the app anything.
bool isClassicPasswordBox(HWND hwnd) {
    wchar_t cls[64] = {};
    if (!hwnd || !GetClassNameW(hwnd, cls, 64)) return false;
    const std::wstring name = cls;
    const bool edit = _wcsicmp(cls, L"Edit") == 0 || name.find(L"EDIT") != std::wstring::npos ||
                      name.find(L"RichEdit") != std::wstring::npos;
    return edit && (GetWindowLongPtrW(hwnd, GWL_STYLE) & ES_PASSWORD) != 0;
}

HWND focusedChild(HWND foreground) {
    GUITHREADINFO info = {};
    info.cbSize = sizeof(info);
    const DWORD tid = GetWindowThreadProcessId(foreground, nullptr);
    return (tid && GetGUIThreadInfo(tid, &info)) ? info.hwndFocus : nullptr;
}

// Autocomplete popups announce their highlighted row as "focused" while the user keeps typing in the field.
bool isPopupItem(CONTROLTYPEID type) {
    return type == UIA_ListItemControlTypeId || type == UIA_MenuItemControlTypeId || type == UIA_TreeItemControlTypeId ||
           type == UIA_DataItemControlTypeId || type == UIA_ListControlTypeId || type == UIA_MenuControlTypeId ||
           type == UIA_ToolTipControlTypeId;
}
bool isBrowserWindow(HWND hwnd) { // Chrome, Edge, Firefox and every Electron app
    wchar_t cls[64] = {};
    if (!hwnd || !GetClassNameW(hwnd, cls, 64)) return false;
    const std::wstring name = cls;
    return name.rfind(L"Chrome_WidgetWin", 0) == 0 || name.rfind(L"Mozilla", 0) == 0;
}

// Browsers build their accessibility tree on demand. Until it is ready they answer with the window or the page
// instead of the box that really has focus, and that answer always claims "not a password". Do not believe it.
bool isPlaceholderAnswer(IUIAutomationElement* el, CONTROLTYPEID type) {
    if (type == UIA_WindowControlTypeId || type == UIA_PaneControlTypeId || type == 0) return true;
    if (type != UIA_DocumentControlTypeId) return false;
    ComPtr<IUIAutomationValuePattern> value;
    BOOL readOnly = TRUE;
    el->GetCurrentPatternAs(UIA_ValuePatternId, __uuidof(IUIAutomationValuePattern), value.putVoid());
    return !value || FAILED(value->get_CurrentIsReadOnly(&readOnly)) || readOnly;
}
} // namespace

WinFieldMonitor::WinFieldMonitor(Hooks hooks)
    : hooks_(std::move(hooks)), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}

WinFieldMonitor::~WinFieldMonitor() { stop(); }

void WinFieldMonitor::start() {
    if (running_.exchange(true)) return;
    thread_ = std::thread(&WinFieldMonitor::workerMain, this);
}

void WinFieldMonitor::stop() {
    if (!running_.exchange(false)) return;
    SetEvent(wake_.get());
    if (thread_.joinable()) thread_.join();
}

FieldSafety WinFieldMonitor::fieldSafety() {
    // Focus notifications are asynchronous; this comparison closes the gap right after an app switch.
    const HWND fg = GetForegroundWindow();
    if (fg != classifiedWindow_.load(std::memory_order_acquire)) return FieldSafety::Unknown;
    // An app can move focus to another of its controls without any key or click. This asks the window manager, not
    // the app, so it costs about a microsecond and cannot block.
    if (focusedChild(fg) != classifiedControl_.load(std::memory_order_acquire)) return FieldSafety::Unknown;
    return safety_.load(std::memory_order_acquire);
}

bool WinFieldMonitor::isAppExcluded(const std::vector<std::string>& apps) {
    if (apps.empty()) return false;
    const HWND fg = GetForegroundWindow();
    std::lock_guard<std::mutex> lock(appMutex_);
    if (fg != appWindow_ || app_.exe.empty()) {
        app_ = identifyWindow(fg);
        appWindow_ = fg;
    }
    return appMatches(app_, apps);
}

void WinFieldMonitor::trace(const char* what) {
    std::lock_guard<std::mutex> lock(traceMutex_);
    trace_[traceNext_++ % trace_.size()] = {GetTickCount64(), what};
}

void WinFieldMonitor::markUnknown(const char* why) {
    trace(why);
    epoch_.fetch_add(1, std::memory_order_acq_rel);
    safety_.store(FieldSafety::Unknown, std::memory_order_release);
    SetEvent(wake_.get());
}

void WinFieldMonitor::recheckField() { markUnknown("enter"); }

void WinFieldMonitor::requestProbe(uint64_t jumpId) {
    wantedProbe_.store(jumpId, std::memory_order_release);
    markUnknown("caret moved");
}

CaretProbe WinFieldMonitor::probeResult(uint64_t jumpId) {
    std::lock_guard<std::mutex> lock(probeMutex_);
    return probeId_ == jumpId ? probe_ : CaretProbe{};
}

void WinFieldMonitor::publish(uint64_t id, CaretProbe probe) {
    std::lock_guard<std::mutex> lock(probeMutex_);
    probeId_ = id;
    probe_ = std::move(probe);
}

void WinFieldMonitor::onForegroundChanged() {
    markUnknown("foreground changed");
    if (hooks_.focusChanged) hooks_.focusChanged();
}

// Focus moved without any key or click from the user, for example a page moving to its next box.
void WinFieldMonitor::onFocusEvent() { markUnknown("focus event"); }

void WinFieldMonitor::workerMain() {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    {
        UiaSession uia;
        uia.open(kUiaTimeoutMs);
        DWORD wait = 0;
        while (running_.load()) {
            const DWORD woke = WaitForSingleObject(wake_.get(), wait);
            if (!running_.load()) break;
            if (woke == WAIT_OBJECT_0) {
                Sleep(kSettleMs);
                inspect(uia, false);
                wait = kConfirmMs;
            } else {
                inspect(uia, true);
                // Keep trying a field we could not identify; otherwise sleep until something happens.
                const bool unresolved = safety_.load() == FieldSafety::Unknown;
                wait = unresolved ? std::min<DWORD>(100u << std::min(failures_, 4), 1500) : INFINITE;
            }
        }
    }
    if (com) CoUninitialize();
}

void WinFieldMonitor::inspect(UiaSession& uia, bool settled) {
    const uint64_t epoch = epoch_.load(std::memory_order_acquire);
    const uint64_t probeId = wantedProbe_.load(std::memory_order_acquire);
    const HWND fg = GetForegroundWindow();
    const HWND control = focusedChild(fg);

    FieldSafety verdict = FieldSafety::Unknown;
    CaretProbe probe;
    probe.status = CaretProbe::Status::Unavailable;
    std::wstring identity;
    bool transientPopup = false;

    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    if (fgPid == GetCurrentProcessId()) {
        SelfField self;
        if (hooks_.inspectOwnWindow && hooks_.inspectOwnWindow(self)) {
            verdict = self.isPassword ? FieldSafety::Secure : FieldSafety::Safe;
            identity = L"self";
            if (self.known && !self.isPassword) {
                probe.status = CaretProbe::Status::Known;
                probe.textBefore = std::move(self.textBefore);
            }
        }
    } else if (isClassicPasswordBox(control)) {
        verdict = FieldSafety::Secure;
        identity = L"classic-password";
    } else if (ComPtr<IUIAutomationElement> el = uia.focusedElement()) {
        BOOL password = TRUE; // assume the worst if the app will not say
        const bool answered = SUCCEEDED(el->get_CachedIsPassword(&password));
        CONTROLTYPEID type = 0;
        el->get_CachedControlType(&type);
        if (answered && !password && isPopupItem(type) && !lastElement_.empty()) {
            transientPopup = true;
        } else if (answered && !password && isBrowserWindow(fg) && isPlaceholderAnswer(el.get(), type)) {
            // stays Unknown; the worker keeps asking
        } else if (answered) {
            verdict = password ? FieldSafety::Secure : FieldSafety::Safe;
            identity = runtimeIdOf(el.get());
            if (!password) {
                TextBeforeCaret before = textBeforeCaret(el.get(), kTailChars);
                if (before.known) {
                    probe.status = CaretProbe::Status::Known;
                    probe.textBefore = std::move(before.text);
                    probe.truncated = before.truncated;
                }
            }
        }
    }
    probe.typedByEnd = hooks_.charsSinceJump ? hooks_.charsSinceJump() : 0;
    failures_ = (verdict == FieldSafety::Unknown && !transientPopup) ? failures_ + 1 : 0;

    // Something moved while we were asking: this answer describes the past. A new wake-up is already queued.
    if (epoch != epoch_.load(std::memory_order_acquire)) { trace("answer outdated"); return; }
    if (fg != GetForegroundWindow() || control != focusedChild(fg)) {
        trace("focus moved while asking");
        SetEvent(wake_.get());
        return;
    }
    if (transientPopup) { // still typing in the same field underneath
        trace("popup item");
        if (classifiedWindow_.load() == fg && classifiedControl_.load() == control) safety_.store(lastVerdict_, std::memory_order_release);
        if (epoch != epoch_.load(std::memory_order_acquire)) safety_.store(FieldSafety::Unknown, std::memory_order_release);
        return;
    }
    trace(verdict == FieldSafety::Safe ? "safe" : verdict == FieldSafety::Secure ? "secure" : "unidentified");

    const bool newField = verdict != FieldSafety::Unknown && identity != lastElement_;
    if (verdict == FieldSafety::Secure) safety_.store(FieldSafety::Secure, std::memory_order_release);
    if (newField) {
        const bool first = lastElement_.empty();
        lastElement_ = identity;
        // Focus moved on its own. Restart caret tracking, unless this very probe was already asking about it.
        if (!settled && !first && probeId != 0 && probeResult(probeId).status != CaretProbe::Status::Pending) {
            if (hooks_.focusChanged) hooks_.focusChanged();
            return;
        }
    }
    // An app that knew its text a moment ago and has nothing to say now is not more accurate, just busier.
    if (!(settled && probe.status == CaretProbe::Status::Unavailable &&
          probeResult(probeId).status == CaretProbe::Status::Known)) {
        publish(probeId, std::move(probe));
    }
    lastVerdict_ = verdict;
    classifiedWindow_.store(fg, std::memory_order_release);
    classifiedControl_.store(control, std::memory_order_release);
    safety_.store(verdict, std::memory_order_release);
    // markUnknown() may have run between the check above and this store; it must win.
    if (epoch != epoch_.load(std::memory_order_acquire)) safety_.store(FieldSafety::Unknown, std::memory_order_release);
}

std::string WinFieldMonitor::describeForTest() const {
    const FieldSafety s = safety_.load();
    std::string out = s == FieldSafety::Safe ? "safe" : s == FieldSafety::Secure ? "secure" : "unknown";
    std::lock_guard<std::mutex> lock(traceMutex_);
    const ULONGLONG now = GetTickCount64();
    const size_t n = std::min(traceNext_, trace_.size());
    for (size_t i = traceNext_ - n; i < traceNext_; ++i) {
        const TraceEntry& e = trace_[i % trace_.size()];
        out += "\n    -" + std::to_string(now - e.at) + " ms  " + e.what;
    }
    return out;
}
