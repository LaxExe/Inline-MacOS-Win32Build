#pragma once

#include "core/interfaces/IInjector.h"
#include "platform/mac/inject/mac_text_swap.h"
#include <deque>
#include <functional>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <unordered_map>
#include <CoreGraphics/CoreGraphics.h>

class MacInjector : public IInjector {
public:
    MacInjector();
    ~MacInjector() override;

    void start() override;
    void stop() override;
    void enqueue(const InjectionOp& op) override;
    bool executeImmediate(const InjectionOp& op) override;
    void setValidToken(InjectionOp::Source source, int token) override;
    void clearQueue() override;

    // Every key the user presses, before the engine sees it. The time is the event's own.
    void noteKey(uint64_t eventTimestamp);

    // One edit as key presses. An app redraws whenever it catches up with its events, so each event between the first
    // deletion and the finished word is a chance to see the word half fixed. releaseLast moves the key releases after
    // that point. Never mark the presses as repeats: macOS merges those and too little is deleted.
    // False if nothing could be sent.
    bool postEdit(int backspaces, const std::wstring& text, bool releaseLast);

    // Tests only: receives every event instead of the front app.
    void setEventSinkForTest(std::function<void(CGEventRef)> sink) { sink_ = std::move(sink); }
    void setReleaseLastForTest(bool on) { releaseLastForTest_ = on; }

private:
    void post(CGEventRef e);
    void postText(const std::wstring& text);
    std::function<void(CGEventRef)> sink_;
    bool releaseLastForTest_ = false;
    MacTextSwap swap_;
    uint64_t lastKeyNs_ = 0;
    uint64_t lastKeyEditNs_ = 0;
    bool machineSpeed_ = false;

    std::atomic<bool> running_{false};
    std::thread injectorThread_;

    std::mutex queueMutex_;
    std::condition_variable cv_;
    std::deque<InjectionOp> queue_;

    std::atomic<int> validTokens_[4]{{0}, {0}, {0}, {0}};

    int getValidToken(InjectionOp::Source source) const;
    void run();

    CGEventSourceRef eventSource_ = nullptr;
    CGEventRef backspaceDownEvent_ = nullptr;
    CGEventRef backspaceUpEvent_ = nullptr;
    CGEventRef unicodeDownEvent_ = nullptr;
    CGEventRef unicodeUpEvent_ = nullptr;
};
