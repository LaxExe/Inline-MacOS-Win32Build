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
    if (GetForegroundWindow() != classifiedWindow_.load(std::memory_order_acquire)) return FieldSafety::Unknown;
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

void WinFieldMonitor::markUnknown() {
    epoch_.fetch_add(1, std::memory_order_acq_rel);
    safety_.store(FieldSafety::Unknown, std::memory_order_release);
    SetEvent(wake_.get());
}

void WinFieldMonitor::recheckField() { markUnknown(); }

void WinFieldMonitor::requestProbe(uint64_t jumpId) {
    wantedProbe_.store(jumpId, std::memory_order_release);
    markUnknown();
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
    markUnknown();
    if (hooks_.focusChanged) hooks_.focusChanged();
}

// Focus moved without any key or click from the user, for example a page moving to its next box. The current
// classification stands until the worker has looked, which it does immediately.
void WinFieldMonitor::onFocusEvent() { SetEvent(wake_.get()); }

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
    } else if (isClassicPasswordBox(focusedChild(fg))) {
        verdict = FieldSafety::Secure;
        identity = L"classic-password";
    } else if (ComPtr<IUIAutomationElement> el = uia.focusedElement()) {
        BOOL password = TRUE; // assume the worst if the app will not say
        const bool answered = SUCCEEDED(el->get_CachedIsPassword(&password));
        CONTROLTYPEID type = 0;
        el->get_CachedControlType(&type);
        if (answered && !password && isPopupItem(type) && !lastElement_.empty()) {
            transientPopup = true;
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
    if (epoch != epoch_.load(std::memory_order_acquire) || fg != GetForegroundWindow()) {
        if (fg != GetForegroundWindow()) SetEvent(wake_.get());
        return;
    }
    if (transientPopup) return;

    const bool newField = verdict != FieldSafety::Unknown && identity != lastElement_;
    if (verdict == FieldSafety::Secure) safety_.store(FieldSafety::Secure, std::memory_order_release);
    if (newField) {
        const bool first = lastElement_.empty();
        lastElement_ = identity;
        // Focus moved on its own. Restart caret tracking, unless this very probe was already asking about it.
        if (!settled && !first && probeId != 0 && probeResult(probeId).status != CaretProbe::Status::Pending) {
            classifiedWindow_.store(fg, std::memory_order_release);
            if (hooks_.focusChanged) hooks_.focusChanged();
            return;
        }
    }
    // An app that knew its text a moment ago and has nothing to say now is not more accurate, just busier.
    if (!(settled && probe.status == CaretProbe::Status::Unavailable &&
          probeResult(probeId).status == CaretProbe::Status::Known)) {
        publish(probeId, std::move(probe));
    }
    classifiedWindow_.store(fg, std::memory_order_release);
    safety_.store(verdict, std::memory_order_release);
    // markUnknown() may have run between the check above and this store; it must win.
    if (epoch != epoch_.load(std::memory_order_acquire)) safety_.store(FieldSafety::Unknown, std::memory_order_release);
}

std::string WinFieldMonitor::describeForTest() const {
    const FieldSafety s = safety_.load();
    return s == FieldSafety::Safe ? "safe" : s == FieldSafety::Secure ? "secure" : "unknown";
}
