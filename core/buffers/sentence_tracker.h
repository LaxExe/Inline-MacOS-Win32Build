#pragma once

#include <string>

// Tracks sentence boundaries and technical spans (domains, URLs, file paths, emails)
// so periods without trailing whitespace (e.g. "gmail.com", "index.html", "v1.12", "3.14")
// and non-terminal abbreviations ("e.g.", "i.e.", "vs.", "etc.") never trigger false
// sentence capitalization or corrupt technical tokens.
class SentenceTracker {
public:
    SentenceTracker() = default;

    // True if the word currently being finished starts a new sentence and is not inside a technical span.
    bool isSentenceStart() const {
        return state_ == State::SentenceStart && !inTechnicalSpan_;
    }

    // True if the current token is part of a dot/slash/colon/at-sign technical chain
    // (such as "com" in "gmail.com", "html" in "index.html", or path segments in "/usr/local/bin").
    bool isInTechnicalSpan() const {
        return inTechnicalSpan_;
    }

    // Called for every non-boundary character appended to the active word buffer.
    void onCharacter(wchar_t ch);

    // Called AFTER evaluating the finished word at `delimiter`.
    void onWordBoundary(const std::wstring& word, wchar_t delimiter);

    // Called when a boundary delimiter is pressed while the active word buffer is empty.
    void onEmptyBoundary(wchar_t delimiter);

    // Called on Enter / Return.
    void onNewline();

    // Called when cursor position becomes unknown (mouse click, arrow keys, Cmd shortcuts).
    void resetMidSentence();

    // Called on fresh buffer clear / idle purge.
    void resetToSentenceStart();

    // Returns true if `word` (followed by '.') is a known non-terminal abbreviation like "e.g.", "vs.", "etc.".
    static bool isNonTerminalAbbreviation(const std::wstring& word);

private:
    enum class State {
        ActiveSentence,
        PendingSentenceEnd,
        SentenceStart
    };

    State state_ = State::SentenceStart;
    bool inTechnicalSpan_ = false;
    bool afterEllipsis_ = false;
    int consecutiveDots_ = 0;
    wchar_t lastDelimiter_ = L'\0';
};
