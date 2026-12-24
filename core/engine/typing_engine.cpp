#include "core/engine/typing_engine.h"
#include "core/buffers/word_boundary.h"
#include "core/text/chars.h"
#include "core/text/utf.h"
#include "core/tier1/corrector.h"
#include <algorithm>
#include <chrono>

namespace {

constexpr size_t kMaxHistoryChars = 1500;
constexpr size_t kMaxContextWords = 5;
constexpr size_t kMaxCorrectableWord = 40; // longer runs are tokens, hashes or held keys, never typos

const std::wstring kUnknownFragment = L"\x01"; // the word may have begun before we started watching

int64_t steadyNs() { return std::chrono::steady_clock::now().time_since_epoch().count(); }

size_t commonPrefix(const std::wstring& a, const std::wstring& b) {
    size_t p = 0;
    while (p < a.size() && p < b.size() && a[p] == b[p]) ++p;
    return p;
}

wchar_t normalizeSpace(wchar_t c) {
    return (c == 0x00A0 || c == 0x2007 || c == 0x202F) ? L' ' : c;
}

// Would this character have been part of the word buffer had we watched it being typed?
bool isWordPart(wchar_t raw) {
    const wchar_t c = normalizeSpace(raw);
    if (isWordBoundary(c)) return false;
    if (chars::isAscii(c)) return c > L' ';
    return c == 0x2019 || chars::isAlpha(c) || (c >= 0x0300 && c <= 0x036F);
}

constexpr size_t kMaxRecent = 8;

bool equalIgnoringCase(const std::wstring& a, const std::wstring& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](wchar_t x, wchar_t y) { return chars::toLower(x) == chars::toLower(y); });
}

std::string inQuotes(const std::wstring& w) { return "\"" + wideToUtf8(w) + "\""; }

} // namespace

bool isUsableTrigger(const std::wstring& trigger) {
    if (trigger.empty() || trigger.size() > kMaxCorrectableWord) return false;
    return std::none_of(trigger.begin(), trigger.end(), [](wchar_t c) { return isWordBoundary(normalizeSpace(c)) || c < L' '; });
}

TypingEngine::TypingEngine(EnginePorts ports, EngineOptions options)
    : ports_(std::move(ports)), options_(options), publishedConfig_(std::make_shared<EngineConfig>()) {
    cfg_ = publishedConfig_;
    currentWord_.chars.reserve(64);
    lastKeyTimeNs_.store(steadyNs(), std::memory_order_relaxed);
    if (options_.strictCaret) {
        historyStartsClean_ = false;
        historyStartsSentence_ = false;
        firstWordAfterJump_ = true;
    }
}

TypingEngine::~TypingEngine() { stop(); }

bool TypingEngine::loadDictionaries(const std::string& unigramPath, const std::string& bigramPath) {
    std::unique_lock<std::shared_mutex> lock(dictMutex_);
    const bool words = dict_.loadDictionary(unigramPath, 0, 1);
    const bool pairs = dict_.loadBigramDictionary(bigramPath);
    // Names, brands and modern vocabulary the frequency list predates. Their counts are too low for them ever to be
    // suggested as a correction; being listed only stops them from being "corrected" into something else.
    const size_t slash = unigramPath.find_last_of("/\\");
    const std::string dir = slash == std::string::npos ? "" : unigramPath.substr(0, slash + 1);
    const bool modern = dict_.loadDictionary(dir + "modern_words_en.txt");
    ngram_ = std::make_unique<NgramPredictor>(dict_);
    return words && pairs && modern;
}

size_t TypingEngine::wordCount() const {
    std::shared_lock<std::shared_mutex> lock(dictMutex_);
    return dict_.wordCount();
}

void TypingEngine::start() {
    if (running_.exchange(true)) return;
    if (!ports_.caretTracker || !ports_.overlay) return; // autocorrect-only build
    ghostThread_ = std::thread(&TypingEngine::ghostWorkerLoop, this);
    llmThread_ = std::thread(&TypingEngine::llmWorkerLoop, this);
}

void TypingEngine::stop() {
    if (!running_.exchange(false)) return;
    { std::lock_guard<std::mutex> lock(ghostMutex_); }
    { std::lock_guard<std::mutex> lock(llmMutex_); }
    ghostCv_.notify_all();
    llmCv_.notify_all();
    if (ghostThread_.joinable()) ghostThread_.join();
    if (llmThread_.joinable()) llmThread_.join();
    dismissGhost();
}

void TypingEngine::setConfig(const AppConfig& cfg) {
    auto next = std::make_shared<EngineConfig>();
    static_cast<AppConfig&>(*next) = cfg;
    for (const TextReplacement& r : cfg.replacements) {
        std::wstring from = utf8ToWide(r.from);
        for (wchar_t& c : from) c = chars::toLower(c);
        if (isUsableTrigger(from) && !r.to.empty()) next->replacementByTrigger[from] = utf8ToWide(r.to);
    }
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        publishedConfig_ = std::move(next);
        configVersion_.fetch_add(1, std::memory_order_release);
    }
    if (!cfg.masterEnabled || !cfg.ghostTextEnabled) dismissGhost();
}

void TypingEngine::setLogSink(std::function<void(const std::string&)> sink) {
    std::lock_guard<std::mutex> lock(logMutex_);
    logSink_ = std::move(sink);
}

void TypingEngine::log(const std::string& msg) {
    std::lock_guard<std::mutex> lock(logMutex_);
    if (logSink_) logSink_(msg);
}

TypingEngine::Stats TypingEngine::stats() const {
    return {nCorrections_.load(), nUndos_.load(), nSkipped_.load(), nInjectFail_.load()};
}

std::wstring TypingEngine::trackedTextForTest() {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return history_;
}

// ---------------------------------------------------------------------------------------------------------
// Caret tracking
// ---------------------------------------------------------------------------------------------------------

void TypingEngine::notifyCaretJump(CaretJump cause) {
    dismissGhost();
    if (!options_.strictCaret) {
        clearRequested_.store(true, std::memory_order_release);
        return;
    }
    (void)cause; // recorded by callers for readability; every cause is treated with equal suspicion
    charsSinceJump_.store(0, std::memory_order_relaxed);
    const uint64_t id = jumpId_.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (ports_.caretContext) ports_.caretContext->requestProbe(id);
}

void TypingEngine::requestClear() {
    ghostSession_.clearRejected();
    hasBufferedData_.store(false, std::memory_order_relaxed);
    clearRequested_.store(true, std::memory_order_release);
    if (ports_.injector) ports_.injector->clearQueue();
    if (options_.strictCaret) notifyCaretJump(CaretJump::Purge);
    else dismissGhost();
}

void TypingEngine::purgeIfIdle(int64_t idleNs) {
    if (!hasBufferedData_.load(std::memory_order_relaxed)) return;
    if (steadyNs() - lastKeyTimeNs_.load(std::memory_order_relaxed) < idleNs) return;
    requestClear();
    if (logging()) log("[IDLE_TIMEOUT] Inactivity elapsed (>30s). Buffer purged.");
}

// A jump caused by the key being handled right now. The platform has not delivered the key yet, so the
// probe it triggers must (and does) wait for the app to process it.
void TypingEngine::jumpFromInputThread(CaretJump cause) {
    if (!options_.strictCaret) return;
    notifyCaretJump(cause);
    applyPendingJump();
}

void TypingEngine::applyPendingJump() {
    const uint64_t id = jumpId_.load(std::memory_order_acquire);
    if (id == jumpSeen_) return;
    jumpSeen_ = id;
    abandonWord();
    contextWindow_.words.clear();
    history_.clear();
    historyStartsClean_ = false;
    historyStartsSentence_ = false;
    sentenceTracker_.resetMidSentence();
    firstWordAfterJump_ = true;
}

// Rebuilds sentence state and context words from text. Returns the unfinished word at the end.
std::wstring TypingEngine::replayContext(const std::wstring& text) {
    contextWindow_.words.clear();
    std::wstring word;
    bool wholeWord = historyStartsClean_;
    for (wchar_t raw : text) {
        const wchar_t c = normalizeSpace(raw);
        if (!isWordBoundary(c)) {
            sentenceTracker_.onCharacter(c);
            word.push_back(c);
        } else if (word.empty()) {
            sentenceTracker_.onEmptyBoundary(c);
            wholeWord = true;
        } else {
            sentenceTracker_.onWordBoundary(word, c);
            if (wholeWord) contextWindow_.words.push_back(std::move(word));
            wholeWord = true;
            word.clear();
            if (contextWindow_.words.size() > kMaxContextWords) contextWindow_.words.pop_front();
        }
    }
    return word;
}

void TypingEngine::adoptTextBefore(const std::wstring& before, bool startsAtFieldStart) {
    history_ = before.size() > kMaxHistoryChars ? before.substr(before.size() - kMaxHistoryChars) : before;
    historyStartsClean_ = startsAtFieldStart && history_.size() == before.size();
    historyStartsSentence_ = historyStartsClean_;
    if (historyStartsSentence_) sentenceTracker_.resetToSentenceStart();
    else sentenceTracker_.resetMidSentence();
}

// Decides whether the first word typed after a jump is a whole word. On success the surrounding text has been
// adopted as context, so sentence capitalisation and bigram context work from the very first word.
bool TypingEngine::resolveFirstWord(const std::wstring& typed, std::wstring& outFragmentBefore) {
    outFragmentBefore.clear();
    firstWordAfterJump_ = false;
    const CaretProbe probe = ports_.caretContext ? ports_.caretContext->probeResult(jumpSeen_) : CaretProbe{};
    if (probe.status != CaretProbe::Status::Known) {
        // Not knowing is a reason to leave one word alone, never a reason to guess.
        outFragmentBefore = kUnknownFragment;
        return false;
    }

    // The probe may already contain some of the characters typed since the jump: remove the longest match.
    size_t seen = std::min<size_t>({probe.typedByEnd, typed.size(), probe.textBefore.size()});
    while (seen > 0 && probe.textBefore.compare(probe.textBefore.size() - seen, seen, typed, 0, seen) != 0) --seen;
    const std::wstring before = probe.textBefore.substr(0, probe.textBefore.size() - seen);

    adoptTextBefore(before, !probe.truncated);
    if (!before.empty() && isWordPart(before.back())) {
        outFragmentBefore = replayContext(history_);
        if (outFragmentBefore.empty()) outFragmentBefore = kUnknownFragment;
    } else {
        replayContext(history_);
    }
    for (wchar_t c : typed) sentenceTracker_.onCharacter(c);
    appendHistory(typed);
    return outFragmentBefore.empty();
}

// Backspace removed the delimiter in front of the caret, so the caret is now at the end of an earlier word.
// Continue that word instead of treating what follows as a new one.
void TypingEngine::rebuildAfterBoundaryDeleted() {
    size_t start = history_.size();
    while (start > 0 && !isWordBoundary(normalizeSpace(history_[start - 1]))) --start;
    if (start == 0 && !historyStartsClean_) {
        jumpFromInputThread(CaretJump::Nav);
        return;
    }
    if (historyStartsSentence_) sentenceTracker_.resetToSentenceStart();
    else sentenceTracker_.resetMidSentence();
    currentWord_.chars = replayContext(history_);
    currentWordFromGhost_ = false;
}

void TypingEngine::appendHistory(const std::wstring& text) {
    history_ += text;
    if (history_.size() > kMaxHistoryChars) {
        history_.erase(0, history_.size() - kMaxHistoryChars);
        historyStartsClean_ = false;
        historyStartsSentence_ = false;
    }
}

void TypingEngine::popHistory(size_t count) {
    history_.erase(history_.size() - std::min(count, history_.size()));
}

// ---------------------------------------------------------------------------------------------------------
// Key handling
// ---------------------------------------------------------------------------------------------------------

void TypingEngine::bumpToken(InjectionOp::Source source) {
    ++token_;
    ports_.injector->setValidToken(source, token_);
}

void TypingEngine::abandonWord() {
    currentWord_.chars.clear();
    currentWordFromGhost_ = false;
    undoSM_.onOtherKey();
    bumpToken(InjectionOp::TIER1);
}

bool TypingEngine::onKey(const KeyEvent& ev, bool canSwallow) {
    std::lock_guard<std::mutex> lock(stateMutex_);

    if (clearRequested_.exchange(false, std::memory_order_acquire)) {
        currentWord_.chars.clear();
        currentWordFromGhost_ = false;
        contextWindow_.words.clear();
        history_.clear();
        sentenceTracker_.resetToSentenceStart();
        undoSM_.reset();
    }
    if (options_.strictCaret) applyPendingJump();

    const int64_t nowNs = steadyNs();
    lastKeyTimeNs_.store(nowNs, std::memory_order_relaxed);
    hasBufferedData_.store(true, std::memory_order_relaxed);

    // Pick up new settings without ever waiting for the UI thread.
    if (configVersion_.load(std::memory_order_acquire) != cfgVersionSeen_ && configMutex_.try_lock()) {
        cfg_ = publishedConfig_;
        cfgVersionSeen_ = configVersion_.load(std::memory_order_relaxed);
        configMutex_.unlock();
    }

    // Keys typed while we are not allowed to watch leave the caret somewhere unknown, so the next watched key
    // starts from a fresh look at the field.
    auto stopWatching = [&]() {
        dismissGhost();
        abandonWord();
        unwatchedKeys_ = true;
        unwatchedAtJump_ = jumpSeen_;
        return false;
    };
    if (!cfg_->masterEnabled) return stopWatching();
    if (ports_.guard->fieldSafety() == FieldSafety::Secure) return stopWatching();
    if (ports_.guard->isAppExcluded(cfg_->disabledApps)) return stopWatching();
    if (unwatchedKeys_) {
        unwatchedKeys_ = false;
        // If focus has moved since then, the field was already looked at afresh.
        if (jumpSeen_ == unwatchedAtJump_) jumpFromInputThread(CaretJump::Nav);
    }

    if (cfg_->ghostTextEnabled &&
        ghostSession_.shouldSwallowKey(ev.key, ev.mods, ev.isAutorepeat, canSwallow, cfg_->acceptKey, nowNs)) {
        if (ev.isAutorepeat) return true; // held Tab right after an accept
        if (acceptGhost(ev.key, nowNs)) return true;
    }

    if (ev.isShortcut || ev.isUntracked) {
        dismissGhost();
        abandonWord();
        sentenceTracker_.resetMidSentence();
        jumpFromInputThread(ev.isShortcut ? CaretJump::Chord : CaretJump::Untracked);
        return false;
    }

    switch (ev.key) {
        case KeyCode::LeftArrow: case KeyCode::RightArrow: case KeyCode::UpArrow: case KeyCode::DownArrow:
        case KeyCode::Escape: case KeyCode::Home: case KeyCode::End: case KeyCode::PageUp: case KeyCode::PageDown:
            dismissGhost();
            abandonWord();
            sentenceTracker_.resetMidSentence();
            jumpFromInputThread(CaretJump::Nav);
            return false;
        case KeyCode::Backspace:
            return handleBackspace(canSwallow);
        case KeyCode::Return:
            // Enter commits exactly what was typed, always.
            dismissGhost();
            appendHistory(L"\n");
            abandonWord();
            sentenceTracker_.onNewline();
            firstWordAfterJump_ = false; // a new line starts with a new word
            ports_.guard->recheckField();
            return false;
        case KeyCode::Tab:
            dismissGhost();
            abandonWord();
            sentenceTracker_.resetMidSentence();
            jumpFromInputThread(CaretJump::Tab);
            return false;
        default:
            break;
    }

    if (ev.ch == L'\0') {
        dismissGhost();
        undoSM_.onOtherKey();
        return false;
    }
    if (isWordBoundary(ev.ch)) return handleWordBoundary(ev.ch, canSwallow);
    handleCharacter(ev.ch);
    return false;
}

void TypingEngine::handleCharacter(wchar_t ch) {
    sentenceTracker_.onCharacter(ch);
    currentWord_.chars.push_back(ch);
    if (firstWordAfterJump_ && options_.strictCaret) {
        charsSinceJump_.fetch_add(1, std::memory_order_release);
    } else {
        appendHistory(std::wstring(1, ch));
    }
    undoSM_.onOtherKey();
    bumpToken(InjectionOp::TIER1);

    int settleMs = 0;
    if (lastAutocorrectTimeNs_ > 0) {
        const int64_t elapsedMs = (steadyNs() - lastAutocorrectTimeNs_) / 1000000LL;
        if (elapsedMs < 18) settleMs = static_cast<int>(18 - elapsedMs);
    }

    std::wstring remaining;
    if (ghostSession_.onCharacterTyped(ch, remaining)) {
        scheduleGhost(true, remaining, 0, advanceGhost(std::wstring(1, ch), remaining));
    } else {
        if (ports_.overlay) ports_.overlay->hide();
        forgetRendered();
        scheduleGhost(false, L"", settleMs, 0.0);
    }

    if (logging() && ports_.guard->fieldSafety() == FieldSafety::Safe) {
        log("Key typed: '" + wideToUtf8(std::wstring(1, ch)) + "'  |  Current word buffer: " + inQuotes(currentWord_.chars));
    }
}

std::wstring TypingEngine::tailForEdit(int count) const {
    constexpr size_t kEnoughToBeUnique = 40;
    const size_t line = history_.find_last_of(L"\r\n");
    const size_t from = std::max(line == std::wstring::npos ? 0 : line + 1,
                                 history_.size() - std::min(history_.size(), kEnoughToBeUnique));
    std::wstring tail = history_.substr(from);
    return count > 0 && tail.size() >= static_cast<size_t>(count) ? tail : std::wstring();
}

bool TypingEngine::handleBackspace(bool canSwallow) {
    dismissGhost();

    const UndoActionResult undo = cfg_->singleKeyUndoEnabled ? undoSM_.onBackspace() : UndoActionResult{};
    if (undo.type == UndoAction::RevertGhostAccept) {
        bumpToken(InjectionOp::UNDO_CORRECTION);
        const int backspaces = static_cast<int>(undo.correctedText.size()) - (canSwallow ? 0 : 1);
        if (backspaces > 0) {
            InjectionOp op;
            op.type = InjectionOp::BACKSPACE_N;
            op.count = backspaces;
            if (canSwallow) op.before = tailForEdit(op.count);
            op.generation_token = token_;
            op.source = InjectionOp::UNDO_CORRECTION;
            if (!ports_.injector->executeImmediate(op)) {
                nInjectFail_.fetch_add(1, std::memory_order_relaxed);
                abandonWord();
                jumpFromInputThread(CaretJump::Untracked);
                return false;
            }
        }
        popHistory(undo.correctedText.size());
        if (options_.strictCaret && historyStartsClean_) rebuildAfterBoundaryDeleted();
        currentWord_.chars = undo.revertedText;
        currentWordFromGhost_ = false;
        std::wstring contextKey;
        for (const auto& w : contextWindow_.words) contextKey += w + L" ";
        ghostSession_.markRejected(contextKey, undo.correctedText);
        nUndos_.fetch_add(1, std::memory_order_relaxed);
        if (logging()) log("[GHOST_UNDO] Reverted accepted suggestion (" + std::to_string(undo.correctedText.size()) + " chars)");
        return canSwallow;
    }

    if (undo.type == UndoAction::RevertCorrection) {
        bumpToken(InjectionOp::UNDO_CORRECTION);
        const size_t p = commonPrefix(undo.correctedText, undo.revertedText);
        InjectionOp op;
        op.type = InjectionOp::REPLACE_TEXT;
        op.count = static_cast<int>(undo.correctedText.size() - p) + (canSwallow ? 1 : 0);
        op.text = undo.revertedText.substr(p);
        if (canSwallow) op.before = tailForEdit(op.count);
        op.generation_token = token_;
        op.source = InjectionOp::UNDO_CORRECTION;
        if (!ports_.injector->executeImmediate(op)) {
            nInjectFail_.fetch_add(1, std::memory_order_relaxed);
            abandonWord();
            jumpFromInputThread(CaretJump::Untracked);
            return false;
        }
        currentWord_.chars = undo.revertedText;
        currentWordFromGhost_ = false;
        popHistory(undo.correctedText.size() + 1);
        appendHistory(undo.revertedText);
        if (!contextWindow_.words.empty() && contextWindow_.words.back() == undo.correctedText) {
            contextWindow_.words.pop_back();
        }
        nUndos_.fetch_add(1, std::memory_order_relaxed);
        if (!recent_.empty() && recent_.front().original == undo.revertedText) recent_.pop_front();
        if (!lastWasReplacement_ && !equalIgnoringCase(undo.revertedText, undo.correctedText)) {
            std::wstring key = undo.revertedText;
            for (wchar_t& c : key) c = chars::toLower(c);
            if (undoTally_.size() > 512) undoTally_.clear();
            if (++undoTally_[key] == 2 && cfg_->learnFromUndo && rejectedTwice_) rejectedTwice_(undo.revertedText);
        }
        if (options_.strictCaret) {
            // The sentence state already advanced past this word. Rewind it so punctuation that follows is right.
            if (historyStartsSentence_) sentenceTracker_.resetToSentenceStart();
            else sentenceTracker_.resetMidSentence();
            currentWord_.chars = replayContext(history_);
        }
        if (logging()) {
            log("[UNDO_REVERT] " + inQuotes(undo.correctedText) + " -> " + inQuotes(undo.revertedText) + " (" +
                std::to_string(op.count) + " Backspaces + " + inQuotes(op.text) + ")");
        }
        return canSwallow;
    }

    undoSM_.onOtherKey();
    bumpToken(InjectionOp::TIER1);
    if (options_.strictCaret) {
        if (firstWordAfterJump_) {
            jumpFromInputThread(CaretJump::Nav); // what we know about this position is now stale
            return false;
        }
        const bool deletingWord = !currentWord_.chars.empty();
        popHistory(1);
        if (deletingWord) currentWord_.chars.pop_back();
        else rebuildAfterBoundaryDeleted();
    } else {
        if (!currentWord_.chars.empty()) currentWord_.chars.pop_back();
        popHistory(1);
    }
    if (currentWord_.chars.empty()) currentWordFromGhost_ = false;
    else scheduleGhost(false);

    if (logging() && ports_.guard->fieldSafety() == FieldSafety::Safe) {
        log("[BACKSPACE] Current word buffer: " + inQuotes(currentWord_.chars));
    }
    return false;
}

bool TypingEngine::expandReplacement(const std::wstring& word, bool sentenceStart, std::wstring& out) const {
    if (cfg_->replacementByTrigger.empty()) return false;
    std::wstring key = word;
    for (wchar_t& c : key) c = chars::toLower(c);
    const auto it = cfg_->replacementByTrigger.find(key);
    if (it == cfg_->replacementByTrigger.end()) return false;
    out = it->second;
    // "Omw" and a trigger at the start of a sentence both ask for a capital.
    if (chars::isUpper(word.front()) || (sentenceStart && cfg_->sentenceCorrectionEnabled)) out.front() = chars::toUpper(out.front());
    return true;
}

bool TypingEngine::handleWordBoundary(wchar_t delimiter, bool canSwallow) {
    if (currentWord_.chars.empty()) {
        dismissGhost();
        if (firstWordAfterJump_ && options_.strictCaret) {
            std::wstring fragment;
            resolveFirstWord(L"", fragment);
            // The delimiter ends whatever word the caret was resting against.
            if (!fragment.empty() && fragment != kUnknownFragment) {
                appendHistory(std::wstring(1, delimiter));
                undoSM_.onOtherKey();
                sentenceTracker_.onWordBoundary(fragment, delimiter);
                contextWindow_.words.push_back(std::move(fragment));
                if (contextWindow_.words.size() > kMaxContextWords) contextWindow_.words.pop_front();
                return false;
            }
        }
        appendHistory(std::wstring(1, delimiter));
        undoSM_.onOtherKey();
        sentenceTracker_.onEmptyBoundary(delimiter);
        return false;
    }

    const std::wstring word = std::move(currentWord_.chars);
    currentWord_.chars.clear();
    currentWord_.chars.reserve(64);
    const bool fromGhost = currentWordFromGhost_;
    currentWordFromGhost_ = false;

    bool allowed = true;
    std::wstring fragment;
    if (options_.strictCaret) {
        if (firstWordAfterJump_) {
            allowed = resolveFirstWord(word, fragment);
            if (history_.empty()) appendHistory(word); // probe had nothing to offer
        }
        if (word.size() > kMaxCorrectableWord) allowed = false;
    }
    if (ports_.guard->fieldSafety() != FieldSafety::Safe) allowed = false;
    if (!allowed) nSkipped_.fetch_add(1, std::memory_order_relaxed);

    const bool sentenceStart = sentenceTracker_.isSentenceStart();
    const bool inTechSpan = sentenceTracker_.isInTechnicalSpan();
    std::wstring wordForContext = (fragment == kUnknownFragment) ? word : fragment + word;
    std::wstring prevWord;
    if (!sentenceStart && !inTechSpan && !contextWindow_.words.empty()) prevWord = contextWindow_.words.back();

    CorrectionResult correction;
    bool isReplacement = false;
    if (allowed && !fromGhost && !inTechSpan) {
        isReplacement = correction.didCorrect = expandReplacement(word, sentenceStart, correction.corrected);
        if (!isReplacement) {
            std::shared_lock<std::shared_mutex> dictLock(dictMutex_);
            correction = correctWord(word, dict_, *cfg_, sentenceStart, prevWord, delimiter);
        }
    }

    bool swallowed = false;
    bool applied = false;
    if (correction.didCorrect && correction.corrected != word) {
        dismissGhost();
        lastAutocorrectTimeNs_ = steadyNs();
        if (!undoSM_.onWordCorrected(word, correction.corrected).suppressed) {
            bumpToken(InjectionOp::TIER1);
            const size_t p = commonPrefix(word, correction.corrected);
            InjectionOp op;
            op.type = InjectionOp::REPLACE_TEXT;
            op.count = static_cast<int>(word.size() - p) + (canSwallow ? 0 : 1);
            op.text = correction.corrected.substr(p) + delimiter;
            op.endsWithTriggerKey = canSwallow;
            if (canSwallow) op.before = tailForEdit(op.count);
            op.generation_token = token_;
            op.source = InjectionOp::TIER1;
            applied = ports_.injector->executeImmediate(op);
            if (applied) {
                swallowed = canSwallow;
                nCorrections_.fetch_add(1, std::memory_order_relaxed);
                lastWasReplacement_ = isReplacement;
                // Capitalising a word is not something anyone needs to look up later.
                if (!isReplacement && !equalIgnoringCase(word, correction.corrected)) {
                    recent_.push_front({word, correction.corrected});
                    if (recent_.size() > kMaxRecent) recent_.pop_back();
                }
                popHistory(word.size());
                appendHistory(correction.corrected + std::wstring(1, delimiter));
                wordForContext = correction.corrected;
                if (logging()) {
                    log("[CORRECTED] " + inQuotes(word) + " -> " + inQuotes(correction.corrected) + " (" +
                        std::to_string(op.count) + " Backspaces + " + inQuotes(op.text) + ")");
                }
            } else {
                // The OS refused the edit: the word stays as typed and there is nothing to undo.
                nInjectFail_.fetch_add(1, std::memory_order_relaxed);
                undoSM_.onOtherKey();
            }
        }
    } else {
        undoSM_.onOtherKey();
        if (logging() && ports_.guard->fieldSafety() == FieldSafety::Safe) {
            log(allowed ? "Word confirmed: " + inQuotes(word) + " (No typo detected)"
                        : "Word left alone: " + inQuotes(word) + " (Caret moved, whole word not seen)");
        }
    }
    if (!applied) appendHistory(std::wstring(1, delimiter));

    sentenceTracker_.onWordBoundary(wordForContext, delimiter);
    if (fragment != kUnknownFragment) { // a half-seen word must not influence the next correction
        contextWindow_.words.push_back(std::move(wordForContext));
        if (contextWindow_.words.size() > kMaxContextWords) contextWindow_.words.pop_front();
    }

    if (delimiter == L' ') {
        std::wstring remaining;
        if (!applied && ghostSession_.onCharacterTyped(L' ', remaining)) {
            scheduleGhost(true, remaining, 0, advanceGhost(L" ", remaining));
        } else {
            if (ports_.overlay) ports_.overlay->hide();
            forgetRendered();
            const int settle = applied ? std::clamp(static_cast<int>(correction.corrected.size()) * 2 + 10, 12, 22) : 0;
            scheduleGhost(false, L"", settle, 0.0);
        }
    } else {
        dismissGhost();
    }
    return swallowed;
}

// ---------------------------------------------------------------------------------------------------------
// Known words
// ---------------------------------------------------------------------------------------------------------

TypingEngine::LastCorrection TypingEngine::lastCorrection() {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return {undoSM_.getLastOriginal(), undoSM_.getLastCorrected(), undoSM_.isEligibleForUndo()};
}

std::wstring TypingEngine::previewCorrection(const std::wstring& word, const std::wstring& previousWord) {
    std::shared_ptr<const EngineConfig> cfg;
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        cfg = publishedConfig_;
    }
    std::unique_lock<std::shared_mutex> lock(dictMutex_); // lookups share scratch space with the input thread
    const auto r = correctWord(word, dict_, *cfg, false, previousWord, L' ');
    return r.didCorrect && r.corrected != word ? r.corrected : std::wstring();
}

std::vector<TypingEngine::RecentCorrection> TypingEngine::recentCorrections() {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return {recent_.begin(), recent_.end()};
}

void TypingEngine::forgetRecentCorrections() {
    std::lock_guard<std::mutex> lock(stateMutex_);
    recent_.clear();
}

void TypingEngine::setRejectedTwiceHandler(std::function<void(const std::wstring&)> fn) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    rejectedTwice_ = std::move(fn);
}

void TypingEngine::undoLastCorrection() {
    auto undo = [this]() {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (options_.strictCaret) applyPendingJump();
        if (undoSM_.isEligibleForUndo()) handleBackspace(true);
    };
    if (ports_.runOnInputThread) ports_.runOnInputThread(undo);
    else undo();
}

void TypingEngine::learnWord(const std::wstring& word) {
    std::wstring lower;
    for (wchar_t c : word) lower.push_back(chars::toLower(c));
    std::unique_lock<std::shared_mutex> lock(dictMutex_);
    dict_.addWord(lower, 1000000);
}
