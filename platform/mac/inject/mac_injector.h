#pragma once

#include "core/interfaces/IInjector.h"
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

    // One edit, ordered so that as little as possible stands between the first deletion and the finished word.
    // False if nothing could be sent.
    bool postEdit(int backspaces, const std::wstring& text);

    // Tests only: receives every event instead of the front app.
    void setEventSinkForTest(std::function<void(CGEventRef)> sink) { sink_ = std::move(sink); }

private:
    void post(CGEventRef e);
    void postText(const std::wstring& text);
    std::function<void(CGEventRef)> sink_;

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
