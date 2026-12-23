#pragma once

#include "core/engine/engine_ports.h"
#include "platform/win/win_common.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <string>

// Talks to InlinePredictor.exe, the separate process that holds the language model. A crash or stall there can
// never take the keyboard down: requests time out, and repeated crashes switch the model off for the session.
class WinPredictorClient final : public IPhrasePredictor {
public:
    WinPredictorClient();
    ~WinPredictorClient() override;

    PredictionResult predict(uint64_t generation, const std::wstring& contextBeforePartial,
                             const std::wstring& partialWord, int maxWords) override;
    bool isReady() const override;

    void shutdownHelper();
    void cancel(); // app is quitting: abandon any request in flight and start no more
    bool isModelAvailable() const { return available_; }
    bool isHelperRunning() const { return running_.load(); }
    bool isCircuitTripped() const { return tripped_.load(); }
    int64_t lastLatencyMs() const { return latencyMs_.load(); }

private:
    bool ensureStarted();
    void close(bool crashed);
    bool transfer(bool write, void* data, DWORD size, DWORD timeoutMs);

    std::mutex mutex_;
    std::wstring helperPath_, modelPath_;
    bool available_ = false;
    std::atomic<bool> running_{false}, tripped_{false};
    std::atomic<int64_t> latencyMs_{0};
    std::deque<int64_t> crashes_;
    UniqueHandle process_, job_, pipe_, ioEvent_, cancel_;
    bool warm_ = false;
};
