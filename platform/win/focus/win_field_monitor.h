#pragma once

#include "core/engine/engine_ports.h"
#include "platform/win/focus/foreground_app.h"
#include "platform/win/win_common.h"
#include <array>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

// Knows three things about the focused field: is it safe to edit, which app owns it, and what text sits before
// the caret. All slow work happens on a private worker; the hook thread only reads the latest answers.
//
// Anything that might have moved focus immediately downgrades the field to Unknown, and it stays that way until
// the worker has positively identified it. There is no path from "not sure" to "safe" by timeout.
class WinFieldMonitor final : public IFocusGuard, public ICaretContext {
public:
    struct SelfField { bool isPassword = false; bool known = false; std::wstring textBefore; };
    struct Hooks {
        std::function<uint32_t()> charsSinceJump;
        std::function<void()> focusChanged;                // a different field has focus now
        std::function<bool(SelfField&)> inspectOwnWindow;  // our own UI cannot be queried through UI Automation
    };

    explicit WinFieldMonitor(Hooks hooks);
    ~WinFieldMonitor() override;
    void start();
    void stop();

    // IFocusGuard
    FieldSafety fieldSafety() override;
    bool isAppExcluded(const std::vector<std::string>& apps) override;
    void recheckField() override;
    // ICaretContext
    void requestProbe(uint64_t jumpId) override;
    CaretProbe probeResult(uint64_t jumpId) override;

    void onForegroundChanged(); // from the input monitor
    void onFocusEvent();

    std::string describeForTest() const;

private:
    void workerMain();
    void inspect(struct UiaSession& uia, bool settled);
    void markUnknown(const char* why);
    void trace(const char* what);
    void publish(uint64_t id, CaretProbe probe);

    const Hooks hooks_;
    std::thread thread_;
    UniqueHandle wake_;
    std::atomic<bool> running_{false};

    std::atomic<FieldSafety> safety_{FieldSafety::Unknown};
    std::atomic<HWND> classifiedWindow_{nullptr};
    std::atomic<HWND> classifiedControl_{nullptr};
    std::atomic<uint64_t> epoch_{1};   // bumped by every markUnknown(), so a stale answer is never applied
    std::atomic<uint64_t> wantedProbe_{0};

    std::mutex probeMutex_;
    uint64_t probeId_ = 0;
    CaretProbe probe_;

    std::mutex appMutex_;
    HWND appWindow_ = nullptr;
    AppIdentity app_;

    // Recent state changes with timings and never any text, for diagnosing "why was that word not corrected?".
    struct TraceEntry { ULONGLONG at; const char* what; };
    mutable std::mutex traceMutex_;
    std::array<TraceEntry, 48> trace_{};
    size_t traceNext_ = 0;

    std::wstring lastElement_; // worker only
    FieldSafety lastVerdict_ = FieldSafety::Unknown; // worker only
    int failures_ = 0;         // worker only
};
