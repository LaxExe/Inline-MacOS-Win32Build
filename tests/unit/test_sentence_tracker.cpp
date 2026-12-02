#include <gtest/gtest.h>
#include "core/buffers/sentence_tracker.h"
#include "core/buffers/word_boundary.h"
#include "core/tier1/corrector.h"

namespace {

// Simulates typing a full stream of characters through SentenceTracker + correctWord
// using the exact same state machine logic as MainTrayApp.
std::wstring simulateTypingStream(const std::wstring& input, const SymSpellDict& dict, const AppConfig& cfg) {
    SentenceTracker tracker;
    std::wstring currentWord;
    std::wstring prevWord;
    std::wstring output;

    for (wchar_t ch : input) {
        if (ch == L'\n') {
            output += currentWord;
            output.push_back(L'\n');
            currentWord.clear();
            prevWord.clear();
            tracker.onNewline();
            continue;
        }
        if (isWordBoundary(ch)) {
            if (currentWord.empty()) {
                output.push_back(ch);
                tracker.onEmptyBoundary(ch);
                continue;
            }
            bool sentStart = tracker.isSentenceStart();
            bool inTech = tracker.isInTechnicalSpan();
            std::wstring ctxPrev = (!sentStart && !inTech) ? prevWord : L"";
            std::wstring wordOut = currentWord;
            if (!inTech) {
                auto res = correctWord(currentWord, dict, cfg, sentStart, ctxPrev, ch);
                if (res.didCorrect) {
                    wordOut = res.corrected;
                }
            }
            output += wordOut;
            output.push_back(ch);
            prevWord = wordOut;
            tracker.onWordBoundary(wordOut, ch);
            currentWord.clear();
        } else {
            tracker.onCharacter(ch);
            currentWord.push_back(ch);
        }
    }
    output += currentWord;
    return output;
}

class SentenceTrackerTest : public ::testing::Test {
protected:
    static inline SymSpellDict dict;
    static inline AppConfig cfg;
    static void SetUpTestSuite() {
        dict.loadDictionary("dictionaries/frequency_dictionary_en_82_765.txt", 0, 1);
        dict.loadBigramDictionary("dictionaries/frequency_bigramdictionary_en_243_342.txt");
        cfg.maxDictionaryEditDistance = 2;
        cfg.sentenceCorrectionEnabled = true;
    }
};

TEST_F(SentenceTrackerTest, DoesNotCapitalizeDomainExtensions) {
    EXPECT_EQ(simulateTypingStream(L"gmail.com ", dict, cfg), L"gmail.com ");
    EXPECT_EQ(simulateTypingStream(L"email me at lakshman@gmail.com ", dict, cfg), L"Email me at lakshman@gmail.com ");
    EXPECT_EQ(simulateTypingStream(L"visit www.google.com ", dict, cfg), L"Visit www.google.com ");
    EXPECT_EQ(simulateTypingStream(L"check https://github.com/LaxExe/Inline ", dict, cfg), L"Check https://github.com/LaxExe/Inline ");
    EXPECT_EQ(simulateTypingStream(L"open index.html and main.cpp ", dict, cfg), L"Open index.html and main.cpp ");
    EXPECT_EQ(simulateTypingStream(L"version v1.12.0 is out ", dict, cfg), L"Version v1.12.0 is out ");
    EXPECT_EQ(simulateTypingStream(L"pi is 3.14 today ", dict, cfg), L"Pi is 3.14 today ");
}

TEST_F(SentenceTrackerTest, CapitalizesNextSentenceAfterDomainEndsSentence) {
    EXPECT_EQ(
        simulateTypingStream(L"send it to lakshman@gmail.com. then call me on monday ", dict, cfg),
        L"Send it to lakshman@gmail.com. Then call me on Monday "
    );
}

TEST_F(SentenceTrackerTest, DoesNotCapitalizeAfterAbbreviationsOrEllipsis) {
    EXPECT_EQ(simulateTypingStream(L"use tools e.g. inline for typing ", dict, cfg), L"Use tools e.g. inline for typing ");
    EXPECT_EQ(simulateTypingStream(L"that is i.e. very fast ", dict, cfg), L"That is i.e. very fast ");
    EXPECT_EQ(simulateTypingStream(L"apple vs. google today ", dict, cfg), L"Apple vs. google today ");
    EXPECT_EQ(simulateTypingStream(L"docs, notes, etc. work well ", dict, cfg), L"Docs, notes, etc. work well ");
    EXPECT_EQ(simulateTypingStream(L"wait... what happened ", dict, cfg), L"Wait... what happened ");
}

TEST_F(SentenceTrackerTest, CapitalizesNormalSentencesQuotesAndNewlines) {
    EXPECT_EQ(simulateTypingStream(L"hello. world ", dict, cfg), L"Hello. World ");
    EXPECT_EQ(simulateTypingStream(L"hi! how are you? great ", dict, cfg), L"Hi! How are you? Great ");
    EXPECT_EQ(simulateTypingStream(L"he said \"hello.\" then left ", dict, cfg), L"He said \"hello.\" Then left ");
    EXPECT_EQ(simulateTypingStream(L"first line\nsecond line ", dict, cfg), L"First line\nSecond line ");
}

TEST_F(SentenceTrackerTest, FullRealWorldTypingFlow) {
    EXPECT_EQ(
        simulateTypingStream(L"on monday i am flying to california to meet Priya from Cofactor and Ford at BMO and IBM. ", dict, cfg),
        L"On Monday I am flying to California to meet Priya from Cofactor and Ford at BMO and IBM. "
    );
    EXPECT_EQ(
        simulateTypingStream(L"check my user id before wfh on friday in ontario. ", dict, cfg),
        L"Check my user id before wfh on Friday in Ontario. "
    );
}

} // namespace
