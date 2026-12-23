#include "core/buffers/sentence_tracker.h"
#include "core/text/chars.h"
#include <unordered_set>

static std::wstring toLowerAsciiWide(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        out.push_back(static_cast<wchar_t>(chars::toLower(c)));
    }
    return out;
}

static bool isClosingWrapper(wchar_t ch) {
    return ch == L'"' || ch == L'\'' || ch == L')' || ch == L']' || ch == L'}';
}

static bool isOpeningWrapper(wchar_t ch) {
    return ch == L'"' || ch == L'\'' || ch == L'(' || ch == L'[' || ch == L'{';
}

static bool isTechnicalConnector(wchar_t ch) {
    return ch == L'/' || ch == L'\\' || ch == L'@' || ch == L':';
}

bool SentenceTracker::isNonTerminalAbbreviation(const std::wstring& word) {
    if (word.empty()) return false;
    // Single alphabetic letter before '.' (e.g. "e.g.", "i.e.", "U.S.", "J. K.")
    if (word.size() == 1 && chars::isAlpha(word[0])) {
        return true;
    }

    static const std::unordered_set<std::wstring> kAbbreviations = {
        L"eg", L"ie", L"vs", L"etc", L"approx", L"est", L"fig", L"figs",
        L"no", L"nos", L"vol", L"vols", L"pp", L"pg", L"ed", L"eds",
        L"al", L"inc", L"ltd", L"llc", L"corp", L"dept", L"govt",
        L"min", L"max", L"avg", L"tel", L"ext", L"ref", L"refs",
        L"jan", L"feb", L"mar", L"apr", L"jun", L"jul", L"aug",
        L"sep", L"sept", L"oct", L"nov", L"dec",
        L"mon", L"tue", L"tues", L"wed", L"thu", L"thur", L"thurs", L"fri", L"sat", L"sun",
        L"dr", L"mr", L"mrs", L"ms", L"prof", L"sr", L"jr", L"st", L"ave", L"blvd", L"rd", L"ln", L"apt", L"ste",
        L"www", L"http", L"https", L"ftp"
    };
    return kAbbreviations.count(toLowerAsciiWide(word)) > 0;
}

void SentenceTracker::onCharacter(wchar_t ch) {
    // If a non-boundary character arrives immediately after '.', ':', '/', or '\' with NO space,
    // we are inside a domain, filename, version number, URL, or code member access (e.g. "gmail.com", "foo.bar", "v1.12").
    if (lastDelimiter_ == L'.' || lastDelimiter_ == L'/' || lastDelimiter_ == L'\\' || lastDelimiter_ == L':') {
        inTechnicalSpan_ = true;
        if (state_ == State::PendingSentenceEnd) {
            state_ = State::ActiveSentence;
        }
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        lastDelimiter_ = L'\0';
        return;
    }

    if (ch == L'@' || ch == L'#' || ch == L'$' || ch == L'~') {
        inTechnicalSpan_ = true;
    }

    // If a character arrived right after '!' or '?' without a space (e.g. "foo?bar=1"), cancel pending sentence end.
    if (state_ == State::PendingSentenceEnd) {
        state_ = State::ActiveSentence;
    }
    consecutiveDots_ = 0;
    afterEllipsis_ = false;
    lastDelimiter_ = L'\0';
}

void SentenceTracker::onWordBoundary(const std::wstring& word, wchar_t delimiter) {
    lastDelimiter_ = delimiter;

    if (delimiter == L'\n' || delimiter == L'\r') {
        onNewline();
        return;
    }

    if (delimiter == L' ' || delimiter == L'\t') {
        inTechnicalSpan_ = false;
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        state_ = State::ActiveSentence;
        return;
    }

    if (delimiter == L'.') {
        consecutiveDots_ = 1;
        afterEllipsis_ = false;
        // Arm PendingSentenceEnd unless this is a known non-terminal abbreviation (e.g. "e.g.", "vs.").
        // If another letter arrives immediately without whitespace (e.g. "gmail.com" or "co.uk"),
        // onCharacter() cancels PendingSentenceEnd and keeps technical-span protection active.
        if (isNonTerminalAbbreviation(word)) {
            state_ = State::ActiveSentence;
        } else {
            state_ = State::PendingSentenceEnd;
        }
        return;
    }

    if (delimiter == L'!' || delimiter == L'?') {
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        state_ = State::PendingSentenceEnd;
        return;
    }

    if (isTechnicalConnector(delimiter)) {
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        if (delimiter == L'/' || delimiter == L'\\' || delimiter == L'@') {
            inTechnicalSpan_ = true;
        }
        state_ = State::ActiveSentence;
        return;
    }

    // Commas, semicolons, quotes, brackets attached to a finished word end any technical span only on whitespace,
    // except punctuation like ',' or ';' normally ends a sentence clause cleanly.
    if (delimiter == L',' || delimiter == L';') {
        inTechnicalSpan_ = false;
    }
    consecutiveDots_ = 0;
    afterEllipsis_ = false;
    state_ = State::ActiveSentence;
}

void SentenceTracker::onEmptyBoundary(wchar_t delimiter) {
    if (delimiter == L'\n' || delimiter == L'\r') {
        onNewline();
        return;
    }

    if (delimiter == L' ' || delimiter == L'\t') {
        inTechnicalSpan_ = false;
        if (state_ == State::PendingSentenceEnd && !afterEllipsis_) {
            state_ = State::SentenceStart;
        }
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        lastDelimiter_ = delimiter;
        return;
    }

    if (delimiter == L'.') {
        ++consecutiveDots_;
        if (consecutiveDots_ >= 2) {
            // Ellipsis (".." / "...") should not capitalize the following word
            afterEllipsis_ = true;
            state_ = State::ActiveSentence;
        } else if (!inTechnicalSpan_) {
            state_ = State::PendingSentenceEnd;
        }
        lastDelimiter_ = delimiter;
        return;
    }

    if (delimiter == L'!' || delimiter == L'?') {
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        if (!inTechnicalSpan_) {
            state_ = State::PendingSentenceEnd;
        }
        lastDelimiter_ = delimiter;
        return;
    }

    // Closing quotes/brackets after '.'/'!'/'?' (e.g. `Hello." Next`) keep PendingSentenceEnd armed.
    // Opening quotes/brackets at SentenceStart (e.g. `Hello. "This`) keep SentenceStart armed.
    if (isClosingWrapper(delimiter) && state_ == State::PendingSentenceEnd) {
        lastDelimiter_ = delimiter;
        return;
    }
    if (isOpeningWrapper(delimiter) && state_ == State::SentenceStart) {
        lastDelimiter_ = delimiter;
        return;
    }

    if (delimiter == L'/' || delimiter == L'\\' || delimiter == L'@') {
        inTechnicalSpan_ = true;
        state_ = State::ActiveSentence;
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        lastDelimiter_ = delimiter;
        return;
    }

    if (delimiter == L',' || delimiter == L';' || delimiter == L':') {
        if (delimiter != L':') {
            inTechnicalSpan_ = false;
        }
        state_ = State::ActiveSentence;
        consecutiveDots_ = 0;
        afterEllipsis_ = false;
        lastDelimiter_ = delimiter;
        return;
    }

    lastDelimiter_ = delimiter;
}

void SentenceTracker::onNewline() {
    state_ = State::SentenceStart;
    inTechnicalSpan_ = false;
    afterEllipsis_ = false;
    consecutiveDots_ = 0;
    lastDelimiter_ = L'\n';
}

void SentenceTracker::resetMidSentence() {
    state_ = State::ActiveSentence;
    inTechnicalSpan_ = false;
    afterEllipsis_ = false;
    consecutiveDots_ = 0;
    lastDelimiter_ = L'\0';
}

void SentenceTracker::resetToSentenceStart() {
    state_ = State::SentenceStart;
    inTechnicalSpan_ = false;
    afterEllipsis_ = false;
    consecutiveDots_ = 0;
    lastDelimiter_ = L'\0';
}
