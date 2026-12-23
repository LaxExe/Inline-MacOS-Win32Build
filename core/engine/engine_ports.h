#pragma once

#include "core/config/app_config.h"
#include "core/ghost/ghost_layout.h"
#include "core/injection/injection_op.h"
#include "core/interfaces/ICaretTracker.h"
#include "core/interfaces/IInjector.h"
#include "core/predict/ngram_predictor.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Everything the TypingEngine needs from the operating system. Each platform implements these once.

enum class FieldSafety {
    Safe,    // confirmed ordinary text field
    Unknown, // focus just moved and has not been classified yet: never edit, never log
    Secure   // password or otherwise protected field: never even buffer
};

class IFocusGuard {
public:
    virtual ~IFocusGuard() = default;
    // Called on the input thread for every key. Must be lock-free or nearly so.
    virtual FieldSafety fieldSafety() = 0;
    virtual bool isAppExcluded(const std::vector<std::string>& apps) = 0;
    // The last key may have moved focus (Enter submitting a form). Re-check the field asynchronously.
    virtual void recheckField() {}
};

struct CaretProbe {
    enum class Status { Pending, Unavailable, Known } status = Status::Pending;
    std::wstring textBefore;   // text immediately before the caret
    bool truncated = false;    // textBefore does not reach the start of the field
    uint32_t typedByEnd = 0;   // engine.charsSinceJump() sampled after the text was read
};

// Answers "what is in front of the caret?" after the caret moved somewhere we did not track.
class ICaretContext {
public:
    virtual ~ICaretContext() = default;
    virtual void requestProbe(uint64_t jumpId) = 0; // non-blocking
    virtual CaretProbe probeResult(uint64_t jumpId) = 0;
};

class IGhostOverlay {
public:
    virtual ~IGhostOverlay() = default;
    virtual void showLayout(const GhostLayoutResult& layout, uint64_t generation) = 0;
    virtual void hide() = 0;
    virtual void advanceLayout(double deltaX, const std::wstring& remainingText) = 0;
    virtual double measureTextWidth(const std::wstring& text, const std::string& fontName, double fontSize) = 0;
};

class IPhrasePredictor {
public:
    virtual ~IPhrasePredictor() = default;
    virtual PredictionResult predict(uint64_t generation, const std::wstring& contextBeforePartial,
                                     const std::wstring& partialWord, int maxWords) = 0;
    virtual bool isReady() const = 0; // false while the crash breaker is open or power is constrained
};

struct EnginePorts {
    IInjector* injector = nullptr;
    IFocusGuard* guard = nullptr;
    ICaretContext* caretContext = nullptr;   // required for EngineOptions::strictCaret
    ICaretTracker* caretTracker = nullptr;   // ghost text only
    IGhostOverlay* overlay = nullptr;        // ghost text only
    IPhrasePredictor* predictor = nullptr;   // ghost text only

    // Runs fn on the thread that owns the keyboard hook. Injecting from any other thread while holding
    // engine state can deadlock against the hook, so platforms with a hook callback must provide this.
    std::function<void(std::function<void()>)> runOnInputThread;
    std::function<void(bool interactive)> onWorkerThreadStart;
};
