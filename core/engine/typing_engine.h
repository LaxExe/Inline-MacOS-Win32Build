#pragma once

#include "core/buffers/buffers.h"
#include "core/buffers/sentence_tracker.h"
#include "core/engine/engine_ports.h"
#include "core/engine/key_event.h"
#include "core/ghost/ghost_session.h"
#include "core/predict/ngram_predictor.h"
#include "core/tier1/symspell_dict.h"
#include "core/undo/undo_state_machine.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>

struct EngineOptions {
    // Refuse to edit a word unless the engine knows it saw the whole word. Requires EnginePorts::caretContext.
    // Without it, typing the end of an existing word can be "corrected" into garbage ("world" -> "worod").
    bool strictCaret = false;
};

// AppConfig plus lookups prepared once per change, so nothing is built while a key is waiting.
struct EngineConfig : AppConfig {
    std::unordered_map<std::wstring, std::wstring> replacementByTrigger; // lower case trigger
};

// Can this text ever arrive as one word? Triggers may not contain spaces or punctuation that ends a word.
bool isUsableTrigger(const std::wstring& trigger);

// Why the caret is no longer where our own buffer says it is.
enum class CaretJump { Purge, Click, Nav, Chord, Tab, Focus, Untracked };

// The complete typing behaviour of Inline: buffering, autocorrect, single-key undo, sentence tracking and
// ghost text. No UI toolkit and no OS calls, so the identical logic runs (and is tested) on every platform.
//
// Threading: onKey() runs on the platform's keyboard hook thread. Every other public method may be called
// from any thread.
class TypingEngine {
public:
    TypingEngine(EnginePorts ports, EngineOptions options);
    ~TypingEngine();
    TypingEngine(const TypingEngine&) = delete;
    TypingEngine& operator=(const TypingEngine&) = delete;

    bool loadDictionaries(const std::string& unigramPath, const std::string& bigramPath);
    void start(); // starts the ghost text workers
    void stop();

    // Returns true if the platform must swallow the physical key. canSwallow is false for listen-only hooks.
    bool onKey(const KeyEvent& ev, bool canSwallow);

    void setConfig(const AppConfig& cfg);
    void notifyCaretJump(CaretJump cause);
    void requestClear();       // forget everything typed so far
    void purgeIfIdle(int64_t idleNs);
    void dismissGhost();
    void warmUpPredictor();

    // "Add to known words" support.
    struct LastCorrection { std::wstring original, corrected; bool canUndo = false; };
    LastCorrection lastCorrection();
    void undoLastCorrection();
    void learnWord(const std::wstring& word);

    // What would be typed instead of `word`? Empty if it would be left alone. Changes nothing.
    std::wstring previewCorrection(const std::wstring& word, const std::wstring& previousWord);

    // The last few edits, newest first, so the user can say "never do that again". Held in memory only.
    struct RecentCorrection { std::wstring original, corrected; };
    std::vector<RecentCorrection> recentCorrections();
    void forgetRecentCorrections();
    // Called on the input thread once the user has undone the same correction twice.
    void setRejectedTwiceHandler(std::function<void(const std::wstring& original)> fn);

    size_t wordCount() const;
    uint32_t charsSinceJump() const { return charsSinceJump_.load(std::memory_order_acquire); }

    // Diagnostics feed for the live log. Never receives text from unknown or secure fields.
    void setLogSink(std::function<void(const std::string&)> sink);
    void setLogEnabled(bool enabled) { logEnabled_.store(enabled, std::memory_order_relaxed); }

    struct Stats { uint64_t corrections = 0, undos = 0, skippedUnsafe = 0, injectFailures = 0; };
    Stats stats() const;
    std::wstring trackedTextForTest();  // what the engine believes precedes the caret
    std::wstring visibleGhostForTest() const { return ghostSession_.currentVisibleText(); }

private:
    struct GhostRequest {
        uint64_t generation = 0;
        std::vector<std::wstring> contextWords;
        std::wstring partialWord;
        std::wstring typeThroughRemaining;
        std::wstring contextKey;
        std::wstring documentHistory;
        CaretGeometry geom;
        bool isSentenceStart = false;
        bool typeThroughOnly = false;
        bool currentWordFromGhost = false;
        bool afterAcceptChain = false;
        int settleMs = 0;
        double minExpectedCaretX = 0.0;
        double lastCaretY = 0.0;
        std::shared_ptr<const AppConfig> config;
    };

    // Input thread only, stateMutex_ held.
    bool handleWordBoundary(wchar_t delimiter, bool canSwallow);
    void handleCharacter(wchar_t ch);
    bool handleBackspace(bool canSwallow);
    bool acceptGhost(KeyCode key, int64_t nowNs);
    void abandonWord();
    void bumpToken(InjectionOp::Source source);
    void applyPendingJump();
    void jumpFromInputThread(CaretJump cause);
    bool expandReplacement(const std::wstring& word, bool sentenceStart, std::wstring& out) const;
    bool resolveFirstWord(const std::wstring& typed, std::wstring& outFragmentBefore);
    void adoptTextBefore(const std::wstring& before, bool startsAtFieldStart);
    std::wstring replayContext(const std::wstring& text);
    void rebuildAfterBoundaryDeleted();
    void appendHistory(const std::wstring& text);
    void popHistory(size_t count);

    void scheduleGhost(bool typeThroughOnly, const std::wstring& typeThroughText = L"", int settleMs = 0,
                       double minExpectedX = 0.0, bool afterAcceptChain = false);
    double advanceGhost(const std::wstring& consumed, const std::wstring& remaining);
    void ghostWorkerLoop();
    void llmWorkerLoop();
    std::optional<CaretGeometry> queryCaretWithSync(const GhostRequest& req, bool afterSpace);
    TextWidthMeasureFn measureFn() const;
    void present(const GhostLayoutResult& layout, uint64_t generation);
    void rememberRendered(const GhostLayoutResult& layout);
    void forgetRendered();

    bool logging() const { return logEnabled_.load(std::memory_order_relaxed); }
    void log(const std::string& msg);

    EnginePorts ports_;
    const EngineOptions options_;

    SymSpellDict dict_;
    mutable std::shared_mutex dictMutex_;
    std::unique_ptr<NgramPredictor> ngram_;

    std::mutex configMutex_;
    std::shared_ptr<const EngineConfig> publishedConfig_;
    std::atomic<uint64_t> configVersion_{1};
    std::shared_ptr<const EngineConfig> cfg_;
    uint64_t cfgVersionSeen_ = 0;

    std::mutex stateMutex_;
    UndoStateMachine undoSM_;
    SentenceTracker sentenceTracker_;
    CurrentWordBuffer currentWord_;
    ContextWindow contextWindow_;
    std::wstring history_;
    std::wstring tailForEdit(int count) const; // InjectionOp::before for an edit that deletes count characters
    bool historyStartsClean_ = true;     // history_[0] is the start of a word, not the middle of one
    bool historyStartsSentence_ = true;
    std::deque<RecentCorrection> recent_;
    std::unordered_map<std::wstring, int> undoTally_; // survives idle purges, unlike the per-session list in undoSM_
    bool lastWasReplacement_ = false;
    std::function<void(const std::wstring&)> rejectedTwice_;
    int token_ = 0;
    bool currentWordFromGhost_ = false;

    std::atomic<uint64_t> jumpId_{0};
    std::atomic<uint32_t> charsSinceJump_{0};
    uint64_t jumpSeen_ = 0;
    bool firstWordAfterJump_ = false;
    bool unwatchedKeys_ = false;
    uint64_t unwatchedAtJump_ = 0;

    std::atomic<bool> clearRequested_{false};
    std::atomic<bool> hasBufferedData_{false};
    std::atomic<int64_t> lastKeyTimeNs_{0};
    int64_t lastAutocorrectTimeNs_ = 0;

    GhostSession ghostSession_;
    std::atomic<double> lastRenderedCaretX_{0.0};
    std::atomic<double> lastRenderedCaretY_{0.0};
    std::mutex fontMutex_;
    std::string ghostFontName_;
    double ghostFontSize_ = 13.0;

    std::thread ghostThread_, llmThread_;
    std::atomic<bool> running_{false};
    std::mutex ghostMutex_, llmMutex_;
    std::condition_variable ghostCv_, llmCv_;
    std::optional<GhostRequest> pendingGhost_, pendingLlm_;

    std::atomic<bool> logEnabled_{false};
    std::mutex logMutex_;
    std::function<void(const std::string&)> logSink_;

    std::atomic<uint64_t> nCorrections_{0}, nUndos_{0}, nSkipped_{0}, nInjectFail_{0};
};
