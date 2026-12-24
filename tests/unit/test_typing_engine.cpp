#include <gtest/gtest.h>
#include "core/tier1/corrector.h"
#include "tests/unit/engine_harness.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <thread>

namespace {

struct Typing : ::testing::Test {
    // Loading the dictionaries takes about a second, so tests share one engine and start from a fresh document.
    static Harness& shared() { static Harness h; return h; }
    Harness& h = shared();
    void SetUp() override {
        h.docs.assign(1, FakeDoc{});
        h.active = 0;
        h.probeMode = Harness::ProbeMode::Prompt;
        h.refuseInjection = h.excluded = false;
        h.canSwallow = true;
        h.safetyOverride.reset();
        h.ops.clear();
        h.engine.setConfig(AppConfig{});
        h.engine.requestClear();
        h.focus(0);
    }
    void open(const std::wstring& text, size_t caret) {
        h.docs[0].text = text;
        h.click(caret);
    }
};

} // namespace

TEST_F(Typing, CorrectsOnSpaceWithoutTheTypoReachingTheApp) {
    h.type(L"I saw teh ");
    EXPECT_EQ(h.text(), L"I saw the ");
    EXPECT_TRUE(h.lastSwallowed);
    ASSERT_EQ(h.ops.size(), 1u);
    EXPECT_TRUE(h.ops[0].endsWithTriggerKey);
}
TEST_F(Typing, CapitalizesSentences) {
    h.type(L"hello there. how are you? fine");
    EXPECT_EQ(h.text(), L"Hello there. How are you? fine");
}
TEST_F(Typing, EnterNeverCorrects) {
    h.type(L"I saw teh\n");
    EXPECT_EQ(h.text(), L"I saw teh\n");
}
TEST_F(Typing, TabNeverCorrects) {
    h.type(L"I saw teh\t");
    EXPECT_EQ(h.text(), L"I saw teh\t");
}
TEST_F(Typing, BackspaceUndoesAndDoesNotFightTheUser) {
    h.type(L"I saw teh ");
    h.press(KeyCode::Backspace);
    EXPECT_EQ(h.text(), L"I saw teh");
    h.type(L" cat");
    EXPECT_EQ(h.text(), L"I saw teh cat");
}
TEST_F(Typing, UndoWorksWhenTheCorrectionSplitTheWord) {
    h.type(L"thanks alot ");
    EXPECT_EQ(h.text(), L"Thanks a lot ");
    h.press(KeyCode::Backspace);
    EXPECT_EQ(h.text(), L"Thanks alot");
}
TEST_F(Typing, UndoAtSentenceEndKeepsTheNextSentenceCapitalized) {
    h.type(L"I saw teh.");
    h.press(KeyCode::Backspace);
    EXPECT_EQ(h.text(), L"I saw teh");
    h.type(L". ok then");
    EXPECT_EQ(h.text(), L"I saw teh. Ok then");
}

// --- The word-fragment bug: never edit a word that was only partly seen ------------------------------------

TEST_F(Typing, BackspacingIntoAnEarlierWordContinuesThatWord) {
    h.type(L"hello wo \brld ");
    EXPECT_EQ(h.text(), L"Hello world ");
}
TEST_F(Typing, ContinuedWordIsStillCorrectedAsAWhole) {
    h.type(L"we rec \bieve ");
    EXPECT_EQ(h.text(), L"We receive ");
}
TEST_F(Typing, BackspacingAcrossSeveralWordsStaysInSync) {
    h.type(L"one two three\b\b\b\b\b\b\b\bwo four ");
    EXPECT_EQ(h.text(), L"One two four ");
}
TEST_F(Typing, ClickIntoMiddleOfWordNeverCorruptsIt) {
    for (const auto& w : {L"world", L"tomorrow", L"interesting", L"receive", L"meeting", L"people", L"question", L"different"}) {
        const std::wstring word = w;
        for (size_t cut = 1; cut < word.size(); ++cut) {
            open(L"my " + word.substr(0, cut), 3 + cut);
            h.type(word.substr(cut) + L" ");
            EXPECT_EQ(h.text(), L"my " + word + L" ") << "cut at " << cut;
        }
    }
}
TEST_F(Typing, PasteThenContinueTypingNeverCorruptsIt) {
    h.type(L"see ");
    h.paste(L"tomo");
    h.type(L"rrow ");
    EXPECT_EQ(h.text(), L"See tomorrow ");
}
TEST_F(Typing, PauseMidWordNeverCorruptsIt) {
    h.type(L"see tomo");
    h.engine.requestClear(); // 30 second idle purge
    h.pump();
    h.type(L"rrow ");
    EXPECT_EQ(h.text(), L"See tomorrow ");
}
TEST_F(Typing, ClickAfterASpaceStillCorrects) {
    open(L"I saw ", 6);
    h.type(L"teh ");
    EXPECT_EQ(h.text(), L"I saw the ");
}
TEST_F(Typing, ClickMidSentenceDoesNotCapitalize) {
    open(L"I saw the cat", 6);
    h.type(L"all ");
    EXPECT_EQ(h.text(), L"I saw all the cat");
}
TEST_F(Typing, ClickAfterSentenceEndCapitalizes) {
    open(L"Done. ", 6);
    h.type(L"next ");
    EXPECT_EQ(h.text(), L"Done. Next ");
}
TEST_F(Typing, ProbeThatArrivesLateStillGetsTheAnswerRight) {
    h.probeMode = Harness::ProbeMode::Late;
    open(L"I saw ", 6);
    h.type(L"teh ");
    EXPECT_EQ(h.text(), L"I saw the ");
    open(L"my wo", 5);
    h.type(L"rld ");
    EXPECT_EQ(h.text(), L"my world ");
}
TEST_F(Typing, AppsThatHideTheirTextLeaveOnlyTheFirstWordAlone) {
    h.probeMode = Harness::ProbeMode::Unavailable;
    open(L"my wo", 5);
    h.type(L"rld teh ");
    EXPECT_EQ(h.text(), L"my world the ");
}
TEST_F(Typing, ReturningToAnOpaqueAppMidWordIsSafe) {
    h.probeMode = Harness::ProbeMode::Unavailable;
    h.docs[0] = FakeDoc{L"my wo", 5};
    h.focus(0);
    h.type(L"rld recieve ");
    EXPECT_EQ(h.text(), L"my world receive ");
}
TEST_F(Typing, SlowProbeMeansNoEditRatherThanAGuess) {
    h.probeMode = Harness::ProbeMode::Never;
    open(L"my wo", 5);
    h.type(L"rld teh ");
    EXPECT_EQ(h.text(), L"my world the ");
}

// --- Leaving correct words alone ------------------------------------------------------------------------------

TEST_F(Typing, NamesBrandsAndModernWordsAreLeftAlone) {
    for (const wchar_t* w : {L"nasa", L"usa", L"dvd", L"selfie", L"hashtag", L"ebook", L"bitcoin", L"smartwatch", L"photoshop",
                             L"anjali", L"sanjay", L"zhou", L"jayden", L"mohammed", L"sharma", L"biryani", L"poutine", L"lockdown"}) {
        SetUp();
        h.type(std::wstring(L"so ") + w + L" ");
        EXPECT_EQ(h.text(), std::wstring(L"So ") + w + L" ");
    }
}
TEST_F(Typing, ProtectedWordsAreNeverOfferedAsCorrections) {
    for (const auto& [typed, want] : std::vector<std::pair<std::wstring, std::wstring>>{
             {L"teh", L"the"}, {L"adn", L"and"}, {L"taht", L"that"}, {L"wich", L"which"}, {L"yuo", L"you"}, {L"jsut", L"just"},
             {L"thsi", L"this"}, {L"becuase", L"because"}, {L"freind", L"friend"}, {L"peopel", L"people"}, {L"waht", L"what"}}) {
        SetUp();
        h.type(L"so " + typed + L" ");
        EXPECT_EQ(h.text(), L"So " + want + L" ");
    }
}

// --- Text shortcuts, recent corrections, learning -------------------------------------------------------------

TEST_F(Typing, TextShortcutsExpandAndUndo) {
    AppConfig cfg;
    cfg.replacements = {{"omw", "on my way"}, {"addr", "12 King St, Toronto"}, {"teh", "TEH!"}};
    h.engine.setConfig(cfg);
    h.type(L"hi omw. addr, ok Omw ");
    EXPECT_EQ(h.text(), L"Hi on my way. 12 King St, Toronto, ok On my way ");
    h.press(KeyCode::Backspace);
    EXPECT_EQ(h.text(), L"Hi on my way. 12 King St, Toronto, ok Omw");
    h.type(L" and teh ");
    EXPECT_EQ(h.text().substr(h.text().size() - 5), L"TEH! ") << "the user's own shortcut beats the dictionary";
}
TEST_F(Typing, TextShortcutsNeverFireInsideALongerOrHalfSeenWord) {
    AppConfig cfg;
    cfg.replacements = {{"omw", "on my way"}};
    h.engine.setConfig(cfg);
    open(L"see x", 5);
    h.type(L"omw omwx ");
    EXPECT_EQ(h.text().substr(0, 9), L"see xomw ");
    EXPECT_EQ(h.text().find(L"on my way"), std::wstring::npos);
}
TEST_F(Typing, UnusableShortcutTriggersAreIgnored) {
    EXPECT_FALSE(isUsableTrigger(L""));
    EXPECT_FALSE(isUsableTrigger(L"two words"));
    EXPECT_FALSE(isUsableTrigger(L"a.b"));
    EXPECT_TRUE(isUsableTrigger(L"@@"));
    AppConfig cfg;
    cfg.replacements = {{"", "x"}, {"a b", "x"}, {"ok", ""}};
    h.engine.setConfig(cfg);
    h.type(L"it is ok ");
    EXPECT_EQ(h.text(), L"It is ok ");
}
TEST_F(Typing, RecentCorrectionsListRealFixesNewestFirst) {
    h.engine.forgetRecentCorrections();
    h.type(L"hello teh cat recieved it teh ");
    h.press(KeyCode::Backspace); // undone, so no longer listed
    h.engine.requestClear();     // opening the menu clears typing buffers but must keep this list
    const auto r = h.engine.recentCorrections();
    ASSERT_EQ(r.size(), 2u);
    EXPECT_EQ(r[0].original, L"recieved");
    EXPECT_EQ(r[1].corrected, L"the");
}
TEST_F(Typing, UndoingTheSameFixTwiceReportsTheWordOnce) {
    std::vector<std::wstring> learned;
    h.engine.setRejectedTwiceHandler([&](const std::wstring& w) { learned.push_back(w); });
    auto undoOnce = [&] {
        h.type(L"so wierd ");
        ASSERT_EQ(h.text().substr(h.text().size() - 6), L"weird ");
        h.press(KeyCode::Backspace);
        h.engine.requestClear(); // a pause between the two must not reset the count
        h.pump();
        h.type(L"\n");
    };
    undoOnce();
    EXPECT_TRUE(learned.empty());
    undoOnce();
    EXPECT_EQ(learned, std::vector<std::wstring>{L"wierd"});
    AppConfig off;
    off.learnFromUndo = false;
    h.engine.setConfig(off);
    for (int i = 0; i < 2; ++i) { h.type(L"so adress "); h.press(KeyCode::Backspace); h.engine.requestClear(); h.pump(); h.type(L"\n"); }
    EXPECT_EQ(learned.size(), 1u);
    h.engine.setRejectedTwiceHandler(nullptr);
}

// --- Safety ------------------------------------------------------------------------------------------------

TEST_F(Typing, NeverTouchesOrRemembersPasswords) {
    std::vector<std::string> log;
    h.engine.setLogSink([&](const std::string& s) { log.push_back(s); });
    h.engine.setLogEnabled(true);
    h.docs.push_back(FakeDoc{L"", 0, true});
    h.focus(1);
    h.type(L"teh recieve ");
    EXPECT_EQ(h.text(), L"teh recieve ");
    EXPECT_TRUE(h.engine.trackedTextForTest().empty());
    h.engine.setLogEnabled(false);
    h.engine.setLogSink(nullptr);
    for (const auto& line : log) EXPECT_EQ(line.find("teh"), std::string::npos) << line;
}
TEST_F(Typing, LeavingAPasswordBoxDoesNotDelayTheNextField) {
    h.docs.push_back(FakeDoc{L"", 0, true});
    h.focus(1);
    h.type(L"secret");
    h.focus(0);
    const uint64_t probes = h.wanted;
    h.type(L"I saw teh ");
    EXPECT_EQ(h.wanted, probes) << "asked the app a second time for nothing";
    EXPECT_EQ(h.text(), L"I saw the ");
}
TEST_F(Typing, UnclassifiedFieldIsNeverEditedOrLogged) {
    std::vector<std::string> log;
    h.engine.setLogSink([&](const std::string& s) { log.push_back(s); });
    h.engine.setLogEnabled(true);
    h.safetyOverride = FieldSafety::Unknown;
    h.type(L"I saw teh ");
    EXPECT_EQ(h.text(), L"I saw teh ");
    EXPECT_TRUE(log.empty());
    h.engine.setLogEnabled(false);
    h.engine.setLogSink(nullptr);
}
TEST_F(Typing, ExcludedAppsAreLeftAlone) {
    AppConfig cfg;
    cfg.disabledApps = {"code.exe"};
    h.engine.setConfig(cfg);
    h.excluded = true;
    h.type(L"I saw teh ");
    EXPECT_EQ(h.text(), L"I saw teh ");
}
TEST_F(Typing, PausingAndResumingMidWordIsSafe) {
    AppConfig off;
    off.masterEnabled = false;
    h.type(L"see ");
    h.engine.setConfig(off);
    h.type(L"tomo");
    h.engine.setConfig(AppConfig{});
    h.type(L"rrow teh ");
    EXPECT_EQ(h.text(), L"See tomorrow the ");
}
TEST_F(Typing, RefusedInjectionLeavesTextExactlyAsTyped) {
    h.refuseInjection = true;
    h.type(L"I saw teh ");
    EXPECT_EQ(h.text(), L"I saw teh ");
    EXPECT_FALSE(h.lastSwallowed);
    h.press(KeyCode::Backspace); // nothing was corrected, so this is an ordinary backspace
    EXPECT_EQ(h.text(), L"I saw teh");
}
TEST_F(Typing, KnownWordIsLearnedAndRevertedInPlace) {
    h.type(L"ask zorbix ");
    h.type(L"I saw teh ");
    h.engine.undoLastCorrection();
    EXPECT_EQ(h.text().substr(h.text().size() - 5), L"w teh");
}
TEST_F(Typing, HugeTokensAreIgnored) {
    const std::wstring big(500, L'q');
    h.type(big + L" ");
    EXPECT_EQ(h.text(), big + L" ");
}
TEST_F(Typing, ListenOnlyHookStillCorrects) {
    h.canSwallow = false;
    // Without swallowing, the app receives the delimiter after the engine queued its edit; the engine accounts
    // for that with one extra backspace, which only a real event queue orders correctly.
    KeyEvent ev;
    for (wchar_t c : std::wstring(L"saw teh")) { ev.ch = c; h.key(ev); }
    ev.ch = L' ';
    EXPECT_FALSE(h.engine.onKey(ev, false));
    EXPECT_EQ(h.ops.back().count, 3);
    EXPECT_EQ(h.ops.back().text, L"he ");
    EXPECT_FALSE(h.ops.back().endsWithTriggerKey);
}

// --- Fuzzing: a messy human against the real engine ----------------------------------------------------------

namespace {

struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    size_t below(size_t n) { return static_cast<size_t>(next() % n); }
};

bool wordPart(wchar_t c) { return !isWordBoundary(c); }

const std::vector<std::wstring>& vocabulary() {
    static const std::vector<std::wstring> words = [] {
        std::vector<std::wstring> out;
        std::ifstream in("dictionaries/frequency_dictionary_en_82_765.txt", std::ios::binary);
        for (std::string line; std::getline(in, line) && out.size() < 4000;) {
            const std::string w = line.substr(0, line.find(' '));
            out.emplace_back(w.begin(), w.end());
        }
        return out;
    }();
    return words;
}

std::wstring typo(std::wstring w, Rng& r) {
    const size_t i = r.below(w.size());
    switch (r.below(4)) {
        case 0: if (w.size() > 2) w.erase(i, 1); break;
        case 1: w.insert(i, 1, static_cast<wchar_t>(L'a' + r.below(26))); break;
        case 2: if (i + 1 < w.size()) std::swap(w[i], w[i + 1]); break;
        default: w[i] = static_cast<wchar_t>(L'a' + r.below(26)); break;
    }
    return w;
}

} // namespace

// Split into independent seed ranges so shards can run in parallel.
struct TypingFuzz : Typing, ::testing::WithParamInterface<int> {};
INSTANTIATE_TEST_SUITE_P(Seeds, TypingFuzz, ::testing::Range(0, 8));

TEST_P(TypingFuzz, NeverDamagesTextItShouldNotTouch) {
    static SymSpellDict dict;
    dict.loadDictionary("dictionaries/frequency_dictionary_en_82_765.txt");
    dict.loadBigramDictionary("dictionaries/frequency_bigramdictionary_en_243_342.txt");
    dict.loadDictionary("dictionaries/modern_words_en.txt");
    const AppConfig cfg;
    uint64_t keys = 0, corrected = 0, undone = 0, checked = 0;

    const uint64_t first = 1 + static_cast<uint64_t>(GetParam()) * 75;
    for (uint64_t seed = first; seed < first + 75 && !HasFailure(); ++seed) {
        SetUp();
        h.docs.assign(3, FakeDoc{});
        h.docs[2].secure = true;
        h.focus(0);
        Rng r{seed * 0x9E3779B97F4A7C15ULL};
        h.probeMode = static_cast<Harness::ProbeMode>(r.below(4));
        h.lateKeys = static_cast<int>(1 + r.below(4));

        // Presses one key and checks the only thing that may differ from a plain editor is the whole word
        // directly before the caret, replaced by exactly what the corrector says about that whole word.
        auto step = [&](const KeyEvent& ev) {
            const FakeDoc was = h.doc();
            const size_t opsBefore = h.ops.size();
            const bool undoArmed = h.engine.lastCorrection().canUndo;
            const auto last = h.engine.lastCorrection();
            const size_t checkedBefore = h.editsWithKnownText;
            h.key(ev);
            checked += h.editsWithKnownText - checkedBefore;
            ++keys;
            if (h.ops.size() == opsBefore) {
                const FakeDoc now = h.doc();
                h.doc() = was;
                h.deliver(ev);
                EXPECT_EQ(h.doc().text, now.text) << "seed " << seed;
                h.doc() = now;
                return;
            }
            ASSERT_FALSE(was.secure) << "edited a password field, seed " << seed;
            const std::wstring pre = was.text.substr(0, was.caret), post = was.text.substr(was.caret);
            if (ev.key == KeyCode::Backspace) {
                ++undone;
                ASSERT_TRUE(undoArmed);
                const std::wstring tail = last.corrected;
                ASSERT_GE(pre.size(), tail.size() + 1);
                EXPECT_EQ(h.text(), pre.substr(0, pre.size() - tail.size() - 1) + last.original + post) << "seed " << seed;
                return;
            }
            ++corrected;
            size_t s = pre.size();
            while (s > 0 && wordPart(pre[s - 1])) --s;
            const std::wstring word = pre.substr(s), head = pre.substr(0, s);
            std::wstring prev;
            size_t e = s;
            while (e > 0 && !wordPart(pre[e - 1])) --e;
            size_t b = e;
            while (b > 0 && wordPart(pre[b - 1])) --b;
            prev = pre.substr(b, e - b);
            bool explained = false;
            for (bool start : {false, true}) for (const auto& p : {std::wstring(), prev}) {
                const auto c = correctWord(word, dict, cfg, start, p, ev.ch);
                explained = explained || (c.didCorrect && h.text() == head + c.corrected + ev.ch + post);
            }
            const std::wstring tracked = h.engine.trackedTextForTest();
            EXPECT_TRUE(explained) << "seed " << seed << " key " << keys << " probe mode " << static_cast<int>(h.probeMode)
                                   << "\n  tracked: " << std::string(tracked.begin(), tracked.end()) << "\n  before: "
                                   << std::string(pre.begin(), pre.end()) << "|\n  after:  "
                                   << std::string(h.text().begin(), h.text().end());
        };
        auto typeText = [&](const std::wstring& s) {
            for (wchar_t c : s) { if (HasFailure()) return; KeyEvent ev; ev.ch = c; step(ev); }
        };
        auto press = [&](KeyCode k) { KeyEvent ev; ev.key = k; step(ev); };

        for (int action = 0; action < 60 && !HasFailure(); ++action) {
            const auto& v = vocabulary();
            const std::wstring w = v[r.below(v.size())];
            switch (r.below(16)) {
                case 0: case 1: case 2: case 3: typeText(w + L" "); break;
                case 4: case 5: case 6: typeText(typo(w, r) + L" "); break;
                case 7: typeText(typo(w, r) + std::wstring(1, L".,!?;:"[r.below(6)]) + L" "); break;
                case 8: for (size_t n = 1 + r.below(9); n-- && !HasFailure();) press(KeyCode::Backspace); break;
                case 9: typeText(w.substr(0, 1 + r.below(w.size()))); break;
                case 10: h.click(r.below(h.doc().text.size() + 1)); break;
                case 11: for (size_t n = 1 + r.below(5); n--;) press(r.below(2) ? KeyCode::LeftArrow : KeyCode::RightArrow); break;
                case 12: h.paste(w.substr(0, 1 + r.below(w.size()))); break;
                case 13: h.focus(r.below(3)); break;
                case 14: if (r.below(2)) press(KeyCode::Return); else press(KeyCode::Tab); break;
                default: h.engine.requestClear(); h.pump(); h.refuseInjection = r.below(8) == 0; break;
            }
            // Whatever the engine believes precedes the caret must really be there.
            const std::wstring tracked = h.engine.trackedTextForTest();
            const std::wstring real = h.before();
            const bool ok = tracked.size() <= real.size() && real.compare(real.size() - tracked.size(), tracked.size(), tracked) == 0;
            EXPECT_TRUE(ok || h.engine.charsSinceJump() == 0) << "seed " << seed << " action " << action << "\n  tracked: "
                << std::string(tracked.begin(), tracked.end()) << "\n  real:    " << std::string(real.begin(), real.end());
        }
    }
    std::cout << "[ fuzz ] keys=" << keys << " corrections=" << corrected << " undos=" << undone << "\n";
    EXPECT_GT(checked, corrected / 2) << "most edits should say exactly what they replace";
    EXPECT_GT(corrected, 150u);
    EXPECT_GT(undone, 5u);
}

TEST_F(Typing, SettingsAndClicksFromOtherThreadsAreSafe) {
    std::atomic<bool> stop{false};
    std::thread ui([&] {
        for (int i = 0; !stop; ++i) {
            AppConfig cfg;
            cfg.ignoreWords = {"alpha" + std::to_string(i)};
            h.engine.setConfig(cfg);
            h.engine.learnWord(L"zqx" + std::to_wstring(i));
            h.engine.notifyCaretJump(CaretJump::Click);
            (void)h.engine.lastCorrection();
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });
    h.probeMode = Harness::ProbeMode::Never;
    for (int i = 0; i < 400; ++i) h.type(L"I saw teh cat and recieved it. ");
    stop = true;
    ui.join();
    SUCCEED();
}

TEST_F(Typing, KeystrokeLatencyStaysFarBelowTheHookLimit) {
    using clock = std::chrono::steady_clock;
    double worst = 0, total = 0;
    int n = 0;
    for (int i = 0; i < 60; ++i) {
        for (wchar_t c : std::wstring(L"we recieved teh pakage tommorow becuase twowords definately. ")) {
            KeyEvent ev;
            ev.ch = c;
            const auto t0 = clock::now();
            const bool swallowed = h.engine.onKey(ev, true);
            const double us = std::chrono::duration<double, std::micro>(clock::now() - t0).count();
            if (!swallowed) h.deliver(ev);
            total += us;
            worst = std::max(worst, us);
            ++n;
        }
    }
    std::cout << "[ latency ] avg=" << total / n << "us worst=" << worst << "us\n";
    EXPECT_LT(total / n, 500.0);
    EXPECT_LT(worst, 100000.0); // Windows allows at least 200000us before it drops a hook
}
