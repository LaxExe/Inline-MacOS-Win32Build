#pragma once

#include "core/interfaces/IInjector.h"
#include "platform/win/inject/win_text_swap.h"
#include "platform/win/win_common.h"
#include <atomic>
#include <vector>

// The physical key being processed right now, so a correction can end by replaying it verbatim.
struct TriggerKey {
    WORD vk = 0;
    WORD scan = 0;
    bool extended = false;
};

struct HeldShift {
    bool left = false;
    bool right = false;
};

// Pure function, unit tested on its own: everything one edit sends, in order.
std::vector<INPUT> buildInputBatch(const InjectionOp& op, HeldShift shift, const TriggerKey& trigger);

// Types corrections with SendInput. The whole edit goes out in one call, which Windows guarantees is never
// interleaved with the user's own keystrokes.
class WinInjector final : public IInjector {
public:
    void start() override {}
    void stop() override {}
    void enqueue(const InjectionOp& op) override { (void)executeImmediate(op); }
    void clearQueue() override {}
    void setValidToken(InjectionOp::Source, int) override {}
    bool executeImmediate(const InjectionOp& op) override;

    // Hook thread only.
    void setTriggerKey(const TriggerKey& key) { trigger_ = key; triggerReplayed_ = false; }
    bool triggerReplayed() const { return triggerReplayed_; }

private:
    TriggerKey trigger_;
    WinTextSwap swap_;
    bool triggerReplayed_ = false;
};
