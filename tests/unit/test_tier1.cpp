#include <gtest/gtest.h>
#include "core/tier1/corrector.h"

class Tier1Test : public ::testing::Test {
protected:
    static inline SymSpellDict dict;
    static inline AppConfig cfg;
    static void SetUpTestSuite() {
        dict.loadDictionary("dictionaries/frequency_dictionary_en_82_765.txt", 0, 1);
        dict.loadBigramDictionary("dictionaries/frequency_bigramdictionary_en_243_342.txt");
        cfg.maxDictionaryEditDistance = 2;
    }
};

TEST_F(Tier1Test, FixesStrayDigit)        { EXPECT_EQ(correctWord(L"this9", dict, cfg).corrected, L"this"); }
TEST_F(Tier1Test, FixesAdjacentTranspose) { EXPECT_EQ(correctWord(L"teh",   dict, cfg).corrected, L"the");  }
TEST_F(Tier1Test, FixesDistanceTwoTypo)   { EXPECT_EQ(correctWord(L"breidfly", dict, cfg).corrected, L"briefly"); }

TEST_F(Tier1Test, LeavesOutOfScopeWordsUncorrected) {
    // ty0wop / ht exceed what distance-2 lookup can disambiguate — tier-1 must NOT force a guess
    EXPECT_FALSE(correctWord(L"ty0wop", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"ht",     dict, cfg).didCorrect);
}

TEST_F(Tier1Test, LeavesRealUncommonWordAlone) {
    // A name/technical term not in the 82K dict but with no close common-word match under the
    // score-gap threshold (§3.4) must not be "corrected" to an unrelated common word.
    dict.mergePersonalDictionary({{L"kubernetes", 1}});
    EXPECT_FALSE(correctWord(L"kubernetes", dict, cfg).didCorrect);
}

TEST_F(Tier1Test, FixesContractionsAndCleanups) {
    EXPECT_EQ(correctWord(L"dont", dict, cfg).corrected, L"don't");
    EXPECT_EQ(correctWord(L"cant", dict, cfg).corrected, L"can't");
    EXPECT_EQ(correctWord(L"im", dict, cfg).corrected, L"I'm");
    EXPECT_EQ(correctWord(L"i", dict, cfg).corrected, L"I");
    EXPECT_EQ(correctWord(L"knwo", dict, cfg).corrected, L"know");
    EXPECT_EQ(correctWord(L"smothly", dict, cfg).corrected, L"smoothly");
}

TEST_F(Tier1Test, CapitalizesAtSentenceStart) {
    AppConfig sentCfg = cfg;
    sentCfg.sentenceCorrectionEnabled = true;
    EXPECT_EQ(correctWord(L"hello", dict, sentCfg, /*isSentenceStart=*/true).corrected, L"Hello");
    EXPECT_EQ(correctWord(L"dont", dict, sentCfg, /*isSentenceStart=*/true).corrected, L"Don't");
    EXPECT_EQ(correctWord(L"teh", dict, sentCfg, /*isSentenceStart=*/true).corrected, L"The");
}

TEST_F(Tier1Test, AvoidsDistanceTwoOnShortWords) {
    // "asdf" is length 4, distance 2 from "and" — must NOT be corrected to "and"
    EXPECT_FALSE(correctWord(L"asdf", dict, cfg).didCorrect);
}

TEST_F(Tier1Test, DoesNotCapitalizeWhenSentenceCorrectionDisabled) {
    AppConfig noSentCfg = cfg;
    noSentCfg.sentenceCorrectionEnabled = false;
    EXPECT_FALSE(correctWord(L"hey", dict, noSentCfg, /*isSentenceStart=*/true).didCorrect);
    EXPECT_EQ(correctWord(L"hey", dict, noSentCfg, /*isSentenceStart=*/true).corrected, L"hey");
}

TEST_F(Tier1Test, RespectsEditDistanceCeiling) {
    AppConfig cfg1 = cfg; cfg1.maxDictionaryEditDistance = 1;
    // breidfly is distance 2 from "briefly" — with the ceiling set to 1, it must NOT be corrected
    EXPECT_FALSE(correctWord(L"breidfly", dict, cfg1).didCorrect);
}

TEST_F(Tier1Test, FixesDistanceTwoVocabularyTypos) {
    EXPECT_EQ(correctWord(L"breidfly", dict, cfg).corrected, L"briefly");
    EXPECT_EQ(correctWord(L"sharlpy", dict, cfg).corrected, L"sharply");
    EXPECT_EQ(correctWord(L"ccourse", dict, cfg).corrected, L"course");
    EXPECT_EQ(correctWord(L"th", dict, cfg).corrected, L"the");
}

TEST_F(Tier1Test, FixesOgToOf) {
    EXPECT_EQ(correctWord(L"og", dict, cfg).corrected, L"of");
    EXPECT_EQ(correctWord(L"Og", dict, cfg).corrected, L"Of");
    // All-caps "OG" should be preserved as an acronym
    EXPECT_EQ(correctWord(L"OG", dict, cfg).corrected, L"OG");
    EXPECT_FALSE(correctWord(L"OG", dict, cfg).didCorrect);
}

TEST_F(Tier1Test, FixesRunTogetherWords) {
    EXPECT_EQ(correctWord(L"theclass", dict, cfg).corrected, L"the class");
    EXPECT_EQ(correctWord(L"ofevening", dict, cfg).corrected, L"of evening");
    EXPECT_EQ(correctWord(L"timerighte", dict, cfg).corrected, L"time right");
    EXPECT_EQ(correctWord(L"ths", dict, cfg).corrected, L"this");
    EXPECT_EQ(correctWord(L"intdo", dict, cfg).corrected, L"into");
    EXPECT_EQ(correctWord(L"twowords", dict, cfg).corrected, L"two words");
    EXPECT_EQ(correctWord(L"twoWords", dict, cfg).corrected, L"two words");
    EXPECT_EQ(correctWord(L"Twowords", dict, cfg).corrected, L"Two words");
    EXPECT_EQ(correctWord(L"whenI", dict, cfg).corrected, L"when I");
    EXPECT_EQ(correctWord(L"WhenI", dict, cfg).corrected, L"When I");
    EXPECT_EQ(correctWord(L"wheni", dict, cfg).corrected, L"when I");
    EXPECT_EQ(correctWord(L"thatI", dict, cfg).corrected, L"that I");
    EXPECT_EQ(correctWord(L"ifI", dict, cfg).corrected, L"if I");
    EXPECT_EQ(correctWord(L"whatI", dict, cfg).corrected, L"what I");
    EXPECT_EQ(correctWord(L"andI", dict, cfg).corrected, L"and I");
    EXPECT_EQ(correctWord(L"atleast", dict, cfg).corrected, L"at least");
    EXPECT_EQ(correctWord(L"eachother", dict, cfg).corrected, L"each other");
    EXPECT_EQ(correctWord(L"ofcourse", dict, cfg).corrected, L"of course");
    EXPECT_EQ(correctWord(L"ogcourse", dict, cfg).corrected, L"of course");
}

TEST_F(Tier1Test, ContextDisambiguatesHeloToHelpOrHello) {
    // With previous word "need", "helo" must correct to "help"
    EXPECT_EQ(correctWord(L"helo", dict, cfg, false, L"need").corrected, L"help");
    // With previous word "please", "helo" must correct to "help"
    EXPECT_EQ(correctWord(L"helo", dict, cfg, false, L"please").corrected, L"help");
    // With previous word "for", "helo" must correct to "help"
    EXPECT_EQ(correctWord(L"helo", dict, cfg, false, L"for").corrected, L"help");
    // With previous word "can", "helo" must correct to "help"
    EXPECT_EQ(correctWord(L"helo", dict, cfg, false, L"can").corrected, L"help");
    // With previous word "some", "helo" must correct to "help"
    EXPECT_EQ(correctWord(L"helo", dict, cfg, false, L"some").corrected, L"help");
    // With previous word "say", "helo" must correct to "hello"
    EXPECT_EQ(correctWord(L"helo", dict, cfg, false, L"say").corrected, L"hello");
    // Without context (or at sentence start), "helo" corrects to "hello"
    EXPECT_EQ(correctWord(L"helo", dict, cfg, false, L"").corrected, L"hello");
}

TEST_F(Tier1Test, ContextDisambiguatesHomophonesAndConfusions) {
    // "frm" is distance 1 from both "from" and "form"
    EXPECT_EQ(correctWord(L"frm", dict, cfg, false, L"away").corrected, L"from");
    EXPECT_EQ(correctWord(L"frm", dict, cfg, false, L"application").corrected, L"form");
}

TEST_F(Tier1Test, PreservesSlangAndTechWords) {
    // Slang acronyms must NOT be corrupted or corrected to arbitrary English words
    EXPECT_FALSE(correctWord(L"gng", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"gng", dict, cfg).corrected, L"gng");

    EXPECT_FALSE(correctWord(L"brb", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"brb", dict, cfg).corrected, L"brb");

    EXPECT_FALSE(correctWord(L"ttyl", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"ttyl", dict, cfg).corrected, L"ttyl");

    EXPECT_FALSE(correctWord(L"idk", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"idk", dict, cfg).corrected, L"idk");

    EXPECT_FALSE(correctWord(L"ngl", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"ngl", dict, cfg).corrected, L"ngl");

    EXPECT_FALSE(correctWord(L"tbh", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"tbh", dict, cfg).corrected, L"tbh");

    // Developer terminology must be preserved as valid words
    EXPECT_FALSE(correctWord(L"repo", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"repo", dict, cfg).corrected, L"repo");

    EXPECT_FALSE(correctWord(L"dev", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"dev", dict, cfg).corrected, L"dev");

    EXPECT_FALSE(correctWord(L"pr", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"pr", dict, cfg).corrected, L"pr");

    EXPECT_FALSE(correctWord(L"cli", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"cli", dict, cfg).corrected, L"cli");
}

TEST_F(Tier1Test, ContextDisambiguatesRepoAndSlang) {
    // In developer contexts, typos like "reop" disambiguate to "repo" using bigrams
    EXPECT_EQ(correctWord(L"reop", dict, cfg, false, L"clone").corrected, L"repo");
    EXPECT_EQ(correctWord(L"reop", dict, cfg, false, L"git").corrected, L"repo");
    EXPECT_EQ(correctWord(L"reop", dict, cfg, false, L"this").corrected, L"repo");
    EXPECT_EQ(correctWord(L"reop", dict, cfg, false, L"the").corrected, L"repo");
}

TEST_F(Tier1Test, AutocorrectsIbmToBimByDefault) {
    // Before adding to known words, "IBM" is corrected to "BIM"
    auto res = correctWord(L"IBM", dict, cfg);
    EXPECT_TRUE(res.didCorrect);
    EXPECT_EQ(res.corrected, L"BIM");
}

TEST_F(Tier1Test, StopsAutocorrectingIbmWhenInIgnoreWords) {
    AppConfig customCfg = cfg;
    customCfg.ignoreWords.push_back("IBM");
    auto res = correctWord(L"IBM", dict, customCfg);
    EXPECT_FALSE(res.didCorrect);
    EXPECT_EQ(res.corrected, L"IBM");

    // Case-insensitive check: "ibm" typed also protected
    auto resLower = correctWord(L"ibm", dict, customCfg);
    EXPECT_FALSE(resLower.didCorrect);
    EXPECT_EQ(resLower.corrected, L"ibm");
}

TEST_F(Tier1Test, PreservesOrdinalsAndNumericUnits) {
    const std::vector<std::wstring> ordinals = {
        L"1st", L"2nd", L"3rd", L"4th", L"5th", L"6th", L"7th", L"8th", L"9th",
        L"10th", L"11th", L"12th", L"13th", L"20th", L"21st", L"22nd", L"23rd",
        L"24th", L"100th", L"101st", L"102nd", L"103rd", L"1ST", L"2ND", L"3RD", L"4TH"
    };
    for (const auto& ord : ordinals) {
        auto res = correctWord(ord, dict, cfg, /*isSentenceStart=*/false);
        EXPECT_FALSE(res.didCorrect) << "Ordinal should not be autocorrected";
        EXPECT_EQ(res.corrected, ord);

        auto resStart = correctWord(ord, dict, cfg, /*isSentenceStart=*/true);
        EXPECT_FALSE(resStart.didCorrect) << "Ordinal at sentence start should not be autocorrected";
        EXPECT_EQ(resStart.corrected, ord);
    }

    // Pure numbers and common numeric units/times must also remain untouched
    const std::vector<std::wstring> numericTokens = {
        L"100", L"2026", L"5pm", L"10am", L"24h", L"10px", L"100ms", L"16gb", L"3d", L"4k"
    };
    for (const auto& tok : numericTokens) {
        auto res = correctWord(tok, dict, cfg);
        EXPECT_FALSE(res.didCorrect);
        EXPECT_EQ(res.corrected, tok);
    }

    // Stray digit at end of alphabetic word must STILL correct (e.g. "this9" -> "this")
    EXPECT_EQ(correctWord(L"this9", dict, cfg).corrected, L"this");
}

TEST_F(Tier1Test, RepairsStickyShiftCapitalization) {
    EXPECT_EQ(correctWord(L"THis", dict, cfg).corrected, L"This");
    EXPECT_EQ(correctWord(L"HEllo", dict, cfg).corrected, L"Hello");
    EXPECT_EQ(correctWord(L"WOrld", dict, cfg).corrected, L"World");
    EXPECT_EQ(correctWord(L"WHen", dict, cfg).corrected, L"When");
    EXPECT_EQ(correctWord(L"THsi", dict, cfg).corrected, L"This");
    EXPECT_EQ(correctWord(L"DOnt", dict, cfg).corrected, L"Don't");

    // Must never touch short acronyms or mixed-case tech tokens
    EXPECT_FALSE(correctWord(L"iOS", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"macOS", dict, cfg).didCorrect);
}

TEST_F(Tier1Test, CollapsesKeyBounceRepeatedLetters) {
    EXPECT_EQ(correctWord(L"realllly", dict, cfg).corrected, L"really");
    EXPECT_EQ(correctWord(L"hellooo", dict, cfg).corrected, L"hello");
    EXPECT_EQ(correctWord(L"pleeease", dict, cfg).corrected, L"please");
    EXPECT_EQ(correctWord(L"goood", dict, cfg).corrected, L"good");
    EXPECT_EQ(correctWord(L"sooorry", dict, cfg).corrected, L"sorry");
    EXPECT_EQ(correctWord(L"Hellooo", dict, cfg).corrected, L"Hello");
}

TEST_F(Tier1Test, FixesLowercaseIContractionsAndCompoundContractions) {
    EXPECT_EQ(correctWord(L"i'm", dict, cfg).corrected, L"I'm");
    EXPECT_EQ(correctWord(L"i've", dict, cfg).corrected, L"I've");
    EXPECT_EQ(correctWord(L"i'll", dict, cfg).corrected, L"I'll");
    EXPECT_EQ(correctWord(L"i'd", dict, cfg).corrected, L"I'd");
    EXPECT_EQ(correctWord(L"hes", dict, cfg).corrected, L"he's");
    EXPECT_EQ(correctWord(L"shes", dict, cfg).corrected, L"she's");
    EXPECT_EQ(correctWord(L"didint", dict, cfg).corrected, L"didn't");
    EXPECT_EQ(correctWord(L"dosent", dict, cfg).corrected, L"doesn't");
    EXPECT_EQ(correctWord(L"idont", dict, cfg).corrected, L"I don't");
    EXPECT_EQ(correctWord(L"icant", dict, cfg).corrected, L"I can't");
    EXPECT_EQ(correctWord(L"iwont", dict, cfg).corrected, L"I won't");
    EXPECT_EQ(correctWord(L"youdont", dict, cfg).corrected, L"you don't");
    EXPECT_EQ(correctWord(L"wedont", dict, cfg).corrected, L"we don't");
    EXPECT_EQ(correctWord(L"thankyou", dict, cfg).corrected, L"thank you");
    EXPECT_EQ(correctWord(L"incase", dict, cfg).corrected, L"in case");
    EXPECT_EQ(correctWord(L"aswell", dict, cfg).corrected, L"as well");
    EXPECT_EQ(correctWord(L"ot", dict, cfg).corrected, L"to");
    EXPECT_FALSE(correctWord(L"OT", dict, cfg).didCorrect);
}

TEST_F(Tier1Test, ProtectsCodeIdentifiersExtensionsAndTechTerms) {
    const std::vector<std::wstring> protectedTerms = {
        L"cpp", L"tsx", L"jsx", L"yml", L"dmg", L"icns", L"cmake", L"ninja",
        L"claude", L"gemini", L"vercel", L"supabase", L"figma", L"linear",
        L"my_var", L"user_id", L"0xdeadbeef", L"dev@inline.app"
    };
    for (const auto& term : protectedTerms) {
        auto res = correctWord(term, dict, cfg);
        EXPECT_FALSE(res.didCorrect) << "Protected tech/code token should not be autocorrected";
        EXPECT_EQ(res.corrected, term);
    }
}

TEST_F(Tier1Test, FixesMisplacedApostrophesAndCommonRunTogethers) {
    // Misplaced apostrophe in contractions (hitting ' one key early)
    EXPECT_EQ(correctWord(L"do'nt", dict, cfg).corrected, L"don't");
    EXPECT_EQ(correctWord(L"ca'nt", dict, cfg).corrected, L"can't");
    EXPECT_EQ(correctWord(L"wo'nt", dict, cfg).corrected, L"won't");
    EXPECT_EQ(correctWord(L"did'nt", dict, cfg).corrected, L"didn't");
    EXPECT_EQ(correctWord(L"does'nt", dict, cfg).corrected, L"doesn't");
    EXPECT_EQ(correctWord(L"is'nt", dict, cfg).corrected, L"isn't");
    EXPECT_EQ(correctWord(L"was'nt", dict, cfg).corrected, L"wasn't");
    EXPECT_EQ(correctWord(L"would'nt", dict, cfg).corrected, L"wouldn't");
    EXPECT_EQ(correctWord(L"could'nt", dict, cfg).corrected, L"couldn't");
    EXPECT_EQ(correctWord(L"should'nt", dict, cfg).corrected, L"shouldn't");

    // High-frequency missing-space two-word phrases
    EXPECT_EQ(correctWord(L"inthe", dict, cfg).corrected, L"in the");
    EXPECT_EQ(correctWord(L"onthe", dict, cfg).corrected, L"on the");
    EXPECT_EQ(correctWord(L"tothe", dict, cfg).corrected, L"to the");
    EXPECT_EQ(correctWord(L"forthe", dict, cfg).corrected, L"for the");
    EXPECT_EQ(correctWord(L"ofthe", dict, cfg).corrected, L"of the");
    EXPECT_EQ(correctWord(L"andthe", dict, cfg).corrected, L"and the");
    EXPECT_EQ(correctWord(L"withthe", dict, cfg).corrected, L"with the");
    EXPECT_EQ(correctWord(L"thisis", dict, cfg).corrected, L"this is");
    EXPECT_EQ(correctWord(L"iam", dict, cfg).corrected, L"I am");
    EXPECT_EQ(correctWord(L"ithink", dict, cfg).corrected, L"I think");
    EXPECT_EQ(correctWord(L"iwant", dict, cfg).corrected, L"I want");
    EXPECT_EQ(correctWord(L"ineed", dict, cfg).corrected, L"I need");
    EXPECT_EQ(correctWord(L"ihave", dict, cfg).corrected, L"I have");
    EXPECT_EQ(correctWord(L"letme", dict, cfg).corrected, L"let me");
    EXPECT_EQ(correctWord(L"wantto", dict, cfg).corrected, L"want to");
    EXPECT_EQ(correctWord(L"needto", dict, cfg).corrected, L"need to");
    EXPECT_EQ(correctWord(L"haveto", dict, cfg).corrected, L"have to");
    EXPECT_EQ(correctWord(L"goingto", dict, cfg).corrected, L"going to");

    // Fast QWERTY & transposition slips
    EXPECT_EQ(correctWord(L"tge", dict, cfg).corrected, L"the");
    EXPECT_EQ(correctWord(L"yhe", dict, cfg).corrected, L"the");
    EXPECT_EQ(correctWord(L"wrok", dict, cfg).corrected, L"work");
    EXPECT_EQ(correctWord(L"fomr", dict, cfg).corrected, L"form");
    EXPECT_EQ(correctWord(L"rfom", dict, cfg).corrected, L"from");
    EXPECT_EQ(correctWord(L"mkae", dict, cfg).corrected, L"make");
    EXPECT_EQ(correctWord(L"tiem", dict, cfg).corrected, L"time");
    EXPECT_EQ(correctWord(L"baout", dict, cfg).corrected, L"about");
}





