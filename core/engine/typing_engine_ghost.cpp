// Ghost text: accept handling and the two background workers (instant n-gram layer, then the local model).
#include "core/text/crude_words.h"
#include "core/engine/typing_engine.h"
#include "core/text/chars.h"
#include <algorithm>
#include <chrono>
#include <cmath>

void TypingEngine::dismissGhost() {
    ghostSession_.hide();
    forgetRendered();
    if (ports_.overlay) ports_.overlay->hide();
}

void TypingEngine::forgetRendered() {
    lastRenderedCaretX_.store(0.0, std::memory_order_relaxed);
    lastRenderedCaretY_.store(0.0, std::memory_order_relaxed);
}

void TypingEngine::present(const GhostLayoutResult& layout, uint64_t generation) {
    ports_.overlay->showLayout(layout, generation);
    // The input thread may have dismissed the suggestion between our last check and this call.
    if (generation != ghostSession_.currentGeneration() && !ghostSession_.isVisible()) ports_.overlay->hide();
}

void TypingEngine::rememberRendered(const GhostLayoutResult& layout) {
    lastRenderedCaretX_.store(layout.boundingBox.x, std::memory_order_relaxed);
    lastRenderedCaretY_.store(layout.boundingBox.y, std::memory_order_relaxed);
}

TextWidthMeasureFn TypingEngine::measureFn() const {
    IGhostOverlay* overlay = ports_.overlay;
    return [overlay](const std::wstring& text, const std::string& font, double size) {
        return overlay->measureTextWidth(text, font, size);
    };
}

// Slides the visible suggestion past text the user just typed or accepted. Returns the smallest caret X the host
// app may report once it has caught up (0 = no constraint).
double TypingEngine::advanceGhost(const std::wstring& consumed, const std::wstring& remaining) {
    if (!ports_.overlay) return 0.0;
    std::string font;
    double size;
    {
        std::lock_guard<std::mutex> lock(fontMutex_);
        font = ghostFontName_;
        size = ghostFontSize_;
    }
    const double width = ports_.overlay->measureTextWidth(consumed, font, size);
    ports_.overlay->advanceLayout(width, remaining);
    const double prevX = lastRenderedCaretX_.load(std::memory_order_relaxed);
    if (prevX <= 0.0) return 0.0;
    lastRenderedCaretX_.store(prevX + width, std::memory_order_relaxed);
    return prevX + width * 0.7;
}

bool TypingEngine::acceptGhost(KeyCode key, int64_t nowNs) {
    std::wstring accepted;
    std::wstring remaining;
    if (!ghostSession_.consumeAccept(cfg_->ghostAcceptMode, nowNs, accepted, remaining)) return false;

    if (options_.strictCaret && firstWordAfterJump_) {
        std::wstring fragment;
        resolveFirstWord(currentWord_.chars, fragment);
        if (history_.empty()) appendHistory(currentWord_.chars);
    }

    bumpToken(InjectionOp::GHOST_ACCEPT);
    InjectionOp op;
    op.type = InjectionOp::TYPE_TEXT;
    op.text = accepted;
    op.generation_token = token_;
    op.source = InjectionOp::GHOST_ACCEPT;
    if (!ports_.injector->executeImmediate(op)) {
        nInjectFail_.fetch_add(1, std::memory_order_relaxed);
        dismissGhost();
        return false; // let the real Tab through
    }
    undoSM_.onGhostAccepted(accepted, currentWord_.chars);
    appendHistory(accepted);

    std::wstring token;
    for (wchar_t c : currentWord_.chars + accepted) {
        if (c != L' ') {
            token.push_back(c);
        } else if (!token.empty()) {
            contextWindow_.words.push_back(std::move(token));
            if (contextWindow_.words.size() > 5) contextWindow_.words.pop_front();
            token.clear();
        }
    }
    currentWord_.chars = std::move(token);
    currentWordFromGhost_ = !currentWord_.chars.empty();

    const wchar_t last = accepted.back();
    if (last == L'.' || last == L'!' || last == L'?') sentenceTracker_.onWordBoundary(L"", last);
    else sentenceTracker_.resetMidSentence();

    const int settleBase = static_cast<int>(accepted.size()) * 2 + 10;
    if (remaining.empty()) {
        dismissGhost();
        if (!sentenceTracker_.isSentenceStart() && (!currentWord_.chars.empty() || !contextWindow_.words.empty())) {
            scheduleGhost(false, L"", std::clamp(settleBase, 12, 24), 0.0, /*afterAcceptChain=*/true);
        }
    } else {
        const double minX = advanceGhost(accepted, remaining);
        scheduleGhost(true, remaining, std::clamp(settleBase, 12, 28), minX);
    }

    if (logging()) {
        log("[GHOST_ACCEPT] Inserted " + std::to_string(accepted.size()) + " characters via " +
            (key == KeyCode::RightArrow ? "RightArrow" : "Tab"));
    }
    return true;
}

void TypingEngine::scheduleGhost(bool typeThroughOnly, const std::wstring& typeThroughText, int settleMs,
                                 double minExpectedX, bool afterAcceptChain) {
    if (!cfg_->masterEnabled || !cfg_->ghostTextEnabled || !ports_.caretTracker || !ports_.overlay) return;
    if (ports_.guard->isAppExcluded(cfg_->ghostDisabledApps)) {
        dismissGhost();
        return;
    }
    GhostRequest req;
    req.generation = ghostSession_.currentGeneration();
    req.contextWords.assign(contextWindow_.words.begin(), contextWindow_.words.end());
    req.partialWord = currentWord_.chars;
    req.documentHistory = history_;
    req.typeThroughRemaining = typeThroughText;
    req.isSentenceStart = sentenceTracker_.isSentenceStart();
    req.typeThroughOnly = typeThroughOnly;
    req.settleMs = settleMs;
    req.config = cfg_;
    req.currentWordFromGhost = currentWordFromGhost_;
    req.afterAcceptChain = afterAcceptChain;
    req.minExpectedCaretX = minExpectedX;
    req.lastCaretY = lastRenderedCaretY_.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(ghostMutex_);
        pendingGhost_ = std::move(req);
    }
    ghostCv_.notify_one();
}

void TypingEngine::warmUpPredictor() {
    if (!ports_.predictor) return;
    GhostRequest req; // generation 0 never matches a live session, so nothing is ever shown for it
    req.contextKey = L"Hello ";
    req.config = std::make_shared<const AppConfig>();
    {
        std::lock_guard<std::mutex> lock(llmMutex_);
        if (!pendingLlm_) pendingLlm_ = std::move(req);
    }
    llmCv_.notify_one();
}

// Host apps process keystrokes asynchronously. Poll briefly until the reported caret reflects the latest key,
// giving up at once if the user types again.
std::optional<CaretGeometry> TypingEngine::queryCaretWithSync(const GhostRequest& req, bool afterSpace) {
    const double minX = req.minExpectedCaretX;
    wchar_t expectedLast = L'\0';
    if (!req.partialWord.empty()) expectedLast = chars::toLower(req.partialWord.back());
    else if (afterSpace) expectedLast = L' ';

    auto stale = [&]() { return req.generation != ghostSession_.currentGeneration(); };
    auto sameLine = [&](const CaretGeometry& g) {
        return g.isSingleLine || (req.lastCaretY > 0.0 && std::abs(g.caret.y - req.lastCaretY) < 12.0);
    };
    auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };

    std::optional<CaretGeometry> geom;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (stale()) return std::nullopt;
        geom = ports_.caretTracker->getCaretGeometry();
        if (stale()) return std::nullopt;
        if (!geom) {
            if (attempt == 3) return std::nullopt;
            pause(2);
            continue;
        }
        const bool behind = minX > 0.0 && geom->caret.x + 1.2 < minX - 2.0;
        if (sameLine(*geom) && behind) {
            pause(2 + attempt);
            continue;
        }
        if (expectedLast == L'\0' || geom->textTail.empty()) break;
        if (chars::toLower(geom->textTail.back()) == expectedLast) break;
        pause(2 + attempt);
    }
    if (!geom || stale()) return std::nullopt;
    if (sameLine(*geom) && minX > 0.0 && geom->caret.x + 1.2 < minX) geom->caret.x = minX - 1.2;
    return geom;
}

void TypingEngine::ghostWorkerLoop() {
    if (ports_.onWorkerThreadStart) ports_.onWorkerThreadStart(true);

    while (running_.load(std::memory_order_relaxed)) {
        GhostRequest req;
        {
            std::unique_lock<std::mutex> lock(ghostMutex_);
            ghostCv_.wait(lock, [this]() { return !running_.load() || pendingGhost_.has_value(); });
            if (!running_.load()) break;
            req = std::move(*pendingGhost_);
            pendingGhost_.reset();
            if (req.settleMs > 0) {
                ghostCv_.wait_for(lock, std::chrono::milliseconds(req.settleMs), [this, &req]() {
                    return !running_.load() || pendingGhost_.has_value() ||
                           req.generation != ghostSession_.currentGeneration();
                });
                if (!running_.load()) break;
                if (pendingGhost_.has_value()) continue;
            }
        }
        if (req.generation != ghostSession_.currentGeneration()) continue;

        const AppConfig& cfg = *req.config;
        if (!cfg.masterEnabled || !cfg.ghostTextEnabled || ports_.guard->fieldSafety() != FieldSafety::Safe ||
            ports_.guard->isAppExcluded(cfg.disabledApps) || ports_.guard->isAppExcluded(cfg.ghostDisabledApps)) {
            dismissGhost();
            continue;
        }

        const bool isMidWord = !req.partialWord.empty() && !req.currentWordFromGhost;
        const bool afterSpace = (req.partialWord.empty() || req.currentWordFromGhost) && !req.contextWords.empty();

        // Layer 0 first: it is effectively free, and lets keys without a suggestion skip the caret query.
        PredictionResult instant;
        const bool needInstant = !req.typeThroughOnly || req.typeThroughRemaining.empty() ||
                                 req.typeThroughRemaining.find(L' ') == std::wstring::npos;
        if (needInstant && ngram_) {
            std::shared_lock<std::shared_mutex> lock(dictMutex_);
            instant = ngram_->predict(req.contextWords, req.partialWord, cfg.predictionLength, req.isSentenceStart,
                                      req.afterAcceptChain);
        }
        const bool canRunLlm = !req.afterAcceptChain && cfg.smartPredictionsEnabled && ports_.predictor &&
                               ports_.predictor->isReady() &&
                               (!req.contextWords.empty() || !req.documentHistory.empty() || req.partialWord.size() >= 2);
        if (!req.typeThroughOnly && instant.text.empty() && !canRunLlm) {
            if (!ghostSession_.isVisible()) ports_.overlay->hide();
            continue;
        }

        auto geom = queryCaretWithSync(req, afterSpace);
        if (req.generation != ghostSession_.currentGeneration()) continue;
        if (!geom || !geom->atEditableEnd) {
            dismissGhost();
            continue;
        }
        if (geom->textTail.empty()) {
            geom->afterWordChar = !req.partialWord.empty() || req.currentWordFromGhost;
        } else {
            const wchar_t c = geom->textTail.back();
            geom->afterWordChar = c != L' ' && c != L'\t' && c != L'\n' && c != L'\r';
        }
        {
            std::lock_guard<std::mutex> lock(fontMutex_);
            ghostFontName_ = geom->fontName;
            ghostFontSize_ = geom->fontSize;
        }

        // Context for the model: the live field text when available, else what we watched being typed.
        auto withoutPartial = [&](std::wstring src) {
            if (req.partialWord.empty() || src.size() < req.partialWord.size()) return src;
            const size_t off = src.size() - req.partialWord.size();
            for (size_t i = 0; i < req.partialWord.size(); ++i) {
                if (chars::toLower(src[off + i]) != chars::toLower(req.partialWord[i])) return src;
            }
            src.erase(off);
            return src;
        };
        std::wstring fromField = withoutPartial(geom->documentContext);
        std::wstring fromHistory = withoutPartial(req.documentHistory);
        std::wstring contextKey;
        if (!fromField.empty() && fromField.size() >= fromHistory.size()) {
            contextKey = std::move(fromField);
        } else if (!fromHistory.empty()) {
            contextKey = std::move(fromHistory);
        } else {
            for (const auto& w : req.contextWords) contextKey += w + L" ";
            if (!geom->textTail.empty() && contextKey.empty()) contextKey = withoutPartial(geom->textTail);
        }
        constexpr size_t kMaxLlmContextChars = 1500;
        if (contextKey.size() > kMaxLlmContextChars) contextKey.erase(0, contextKey.size() - kMaxLlmContextChars);

        bool rendered = false;
        if (req.typeThroughOnly && !req.typeThroughRemaining.empty()) {
            std::wstring text = req.typeThroughRemaining;
            const std::wstring session = ghostSession_.currentVisibleText();
            if (!session.empty() && session.size() <= text.size()) text = session;
            const bool midWordNow = isMidWord && (text.empty() || text.front() != L' ');
            const auto layout = computeGhostLayout(text, *geom, midWordNow, measureFn(), cfg.ghostStyle);
            if (layout.valid && req.generation == ghostSession_.currentGeneration()) {
                present(layout, req.generation);
                rememberRendered(layout);
                rendered = true;
            }
            if (text.find(L' ') != std::wstring::npos) continue;
        }

        if (!instant.text.empty() && req.generation == ghostSession_.currentGeneration()) {
            const bool midWord = isMidWord && instant.text.front() != L' ';
            const auto layout = computeGhostLayout(instant.text, *geom, midWord, measureFn(), cfg.ghostStyle);
            std::wstring text;
            if (layout.valid) {
                instant.text = layout.fittedText;
                if (ghostSession_.applyCandidatePrediction(req.generation, contextKey, instant, text)) {
                    present(layout, req.generation);
                    rememberRendered(layout);
                    rendered = true;
                    if (logging()) {
                        log("[GHOST_PREDICT] source=Instant words=" + std::to_string(instant.wordCount) +
                            " latency=" + std::to_string(instant.latencyUs) + "us");
                    }
                }
            }
        }
        if (!rendered && !ghostSession_.isVisible()) ports_.overlay->hide();

        if (canRunLlm && req.generation == ghostSession_.currentGeneration() &&
            (!contextKey.empty() || req.partialWord.size() >= 2)) {
            GhostRequest llm = req;
            llm.contextKey = std::move(contextKey);
            llm.geom = *geom;
            {
                std::lock_guard<std::mutex> lock(llmMutex_);
                pendingLlm_ = std::move(llm);
            }
            llmCv_.notify_one();
        }
    }
}

void TypingEngine::llmWorkerLoop() {
    if (ports_.onWorkerThreadStart) ports_.onWorkerThreadStart(false);

    while (running_.load(std::memory_order_relaxed)) {
        GhostRequest req;
        {
            std::unique_lock<std::mutex> lock(llmMutex_);
            llmCv_.wait(lock, [this]() { return !running_.load() || pendingLlm_.has_value(); });
            if (!running_.load()) break;
            req = std::move(*pendingLlm_);
            pendingLlm_.reset();
            if (req.generation != 0) {
                // Coalesce bursts so fast typing does not queue work for text that is already gone.
                llmCv_.wait_for(lock, std::chrono::milliseconds(14), [this, &req]() {
                    return !running_.load() || pendingLlm_.has_value() ||
                           req.generation != ghostSession_.currentGeneration();
                });
                if (!running_.load()) break;
                if (pendingLlm_.has_value() || req.generation != ghostSession_.currentGeneration()) continue;
            }
        }
        if (!ports_.predictor) continue;

        PredictionResult pred = ports_.predictor->predict(req.generation, req.contextKey, req.partialWord,
                                                          maxWordsForLength(req.config->predictionLength));
        if (containsCrudeWord(req.partialWord + pred.text)) continue;
        if (pred.text.empty() || req.generation != ghostSession_.currentGeneration() || !req.geom.atEditableEnd) continue;

        const bool isMidWord = !req.partialWord.empty() && pred.text.front() != L' ';
        const auto layout = computeGhostLayout(pred.text, req.geom, isMidWord, measureFn(), req.config->ghostStyle);
        if (!layout.valid) continue;
        pred.text = layout.fittedText;
        std::wstring text;
        if (!ghostSession_.applyCandidatePrediction(req.generation, req.contextKey, pred, text)) continue;
        const auto finalLayout = (text == layout.fittedText)
            ? layout
            : computeGhostLayout(text, req.geom, isMidWord, measureFn(), req.config->ghostStyle);
        if (!finalLayout.valid) continue;
        present(finalLayout, req.generation);
        rememberRendered(finalLayout);
        if (logging()) {
            log("[GHOST_PREDICT] source=LLM words=" + std::to_string(pred.wordCount) +
                " latency=" + std::to_string(pred.latencyUs / 1000) + "ms");
        }
    }
}
