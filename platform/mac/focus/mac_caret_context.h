#pragma once

#include "core/engine/engine_ports.h"
#include "platform/platform_runtime.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

// Answers "what text is in front of the caret?" on macOS through the Accessibility API.
//
// Every query is a round trip to whatever app has focus, so it all happens on a private worker. The event tap
// thread only posts requests and reads finished answers. When an app will not say, the answer is Unavailable and
// the engine leaves one word alone; this class never guesses.
class MacCaretContext final : public ICaretContext {
public:
    MacCaretContext(std::function<uint32_t()> charsSinceJump, std::function<void()> focusMoved);
    ~MacCaretContext() override;
    void start();
    void stop();

    void requestProbe(uint64_t jumpId) override;
    CaretProbe probeResult(uint64_t jumpId) override;

    // Main thread, on every app switch: listen for that app moving focus by itself (a page jumping to its next box, a
    // dialog opening). There is no click or key to notice in that case.
    void watchFrontmostApp();

    void setOwnFieldInspector(std::function<bool(PlatformRuntime::OwnField&)> fn);

private:
    void workerMain();
    CaretProbe look();
    bool focusReallyMoved();
    void rememberFocus(const void* element); // AXUIElementRef

    const std::function<uint32_t()> charsSinceJump_;
    const std::function<void()> focusMoved_;
    void* observer_ = nullptr;    // AXObserverRef, main thread only
    const void* lastFocus_ = nullptr; // AXUIElementRef, worker only
    bool focusEvent_ = false;
    std::function<bool(PlatformRuntime::OwnField&)> ownField_;

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool running_ = false;
    uint64_t wanted_ = 0;
    uint64_t answered_ = 0;
    CaretProbe answer_;
};
