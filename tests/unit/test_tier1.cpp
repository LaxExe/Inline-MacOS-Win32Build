#include <gtest/gtest.h>
#include "core/predict/ngram_predictor.h"
#include "core/text/crude_words.h"
#include "core/tier1/corrector.h"
#include <fstream>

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

TEST_F(Tier1Test, PreservesIbmBmoCofactorFordAndPopularBrandsByDefault) {
    const std::vector<std::wstring> brands = {
        L"IBM", L"ibm", L"BMO", L"bmo", L"RBC", L"CIBC", L"TD", L"Scotiabank",
        L"Cofactor", L"cofactor", L"Ford", L"ford", L"Nvidia", L"nvidia",
        L"Shopify", L"Uber", L"Airbnb", L"Anthropic", L"OpenAI", L"Databricks",
        L"Cloudflare", L"Stripe", L"MacBook", L"YouTube", L"GitHub", L"LinkedIn",
        L"PayPal", L"WhatsApp", L"AirPods", L"ChatGPT", L"DeepMind", L"TypeScript",
        L"NASA", L"NATO", L"NVDA", L"AAPL", L"YYZ", L"SFO"
    };
    for (const auto& brand : brands) {
        auto res = correctWord(brand, dict, cfg);
        EXPECT_FALSE(res.didCorrect) << "Brand/acronym should not be autocorrected";
        EXPECT_EQ(res.corrected, brand);
    }
}

TEST_F(Tier1Test, StopsAutocorrectingCustomWordWhenInIgnoreWords) {
    // Without ignoreWords, "recieve" corrects to "receive"
    EXPECT_TRUE(correctWord(L"recieve", dict, cfg).didCorrect);

    AppConfig customCfg = cfg;
    customCfg.ignoreWords.push_back("recieve");
    auto res = correctWord(L"recieve", dict, customCfg);
    EXPECT_FALSE(res.didCorrect);
    EXPECT_EQ(res.corrected, L"recieve");

    // Case-insensitive check: "RECIEVE" also protected
    auto resUpper = correctWord(L"RECIEVE", dict, customCfg);
    EXPECT_FALSE(resUpper.didCorrect);
    EXPECT_EQ(resUpper.corrected, L"RECIEVE");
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

TEST_F(Tier1Test, AutoCapitalizesDaysMonthsStatesProvincesAndCountries) {
    // Days of the week + plurals + typos
    EXPECT_EQ(correctWord(L"monday", dict, cfg).corrected, L"Monday");
    EXPECT_EQ(correctWord(L"tuesday", dict, cfg).corrected, L"Tuesday");
    EXPECT_EQ(correctWord(L"wednesday", dict, cfg).corrected, L"Wednesday");
    EXPECT_EQ(correctWord(L"thursday", dict, cfg).corrected, L"Thursday");
    EXPECT_EQ(correctWord(L"friday", dict, cfg).corrected, L"Friday");
    EXPECT_EQ(correctWord(L"saturday", dict, cfg).corrected, L"Saturday");
    EXPECT_EQ(correctWord(L"sunday", dict, cfg).corrected, L"Sunday");
    EXPECT_EQ(correctWord(L"mondays", dict, cfg).corrected, L"Mondays");
    EXPECT_EQ(correctWord(L"modnay", dict, cfg).corrected, L"Monday");
    EXPECT_EQ(correctWord(L"wendesday", dict, cfg).corrected, L"Wednesday");
    EXPECT_EQ(correctWord(L"thrusday", dict, cfg).corrected, L"Thursday");

    // Months (unambiguous + context-sensitive "may" and "march")
    EXPECT_EQ(correctWord(L"january", dict, cfg).corrected, L"January");
    EXPECT_EQ(correctWord(L"february", dict, cfg).corrected, L"February");
    EXPECT_EQ(correctWord(L"feburary", dict, cfg).corrected, L"February");
    EXPECT_EQ(correctWord(L"april", dict, cfg).corrected, L"April");
    EXPECT_EQ(correctWord(L"september", dict, cfg).corrected, L"September");
    EXPECT_EQ(correctWord(L"december", dict, cfg).corrected, L"December");
    EXPECT_EQ(correctWord(L"may", dict, cfg, false, L"in").corrected, L"May");
    EXPECT_EQ(correctWord(L"march", dict, cfg, false, L"next").corrected, L"March");
    EXPECT_FALSE(correctWord(L"may", dict, cfg, false, L"i").didCorrect);
    EXPECT_FALSE(correctWord(L"may", dict, cfg, false, L"this").didCorrect);
    EXPECT_FALSE(correctWord(L"march", dict, cfg, false, L"to").didCorrect);

    // US States & Canadian Provinces + typos
    EXPECT_EQ(correctWord(L"california", dict, cfg).corrected, L"California");
    EXPECT_EQ(correctWord(L"califronia", dict, cfg).corrected, L"California");
    EXPECT_EQ(correctWord(L"texas", dict, cfg).corrected, L"Texas");
    EXPECT_EQ(correctWord(L"florida", dict, cfg).corrected, L"Florida");
    EXPECT_EQ(correctWord(L"ohio", dict, cfg).corrected, L"Ohio");
    EXPECT_EQ(correctWord(L"ontario", dict, cfg).corrected, L"Ontario");
    EXPECT_EQ(correctWord(L"quebec", dict, cfg).corrected, L"Quebec");
    EXPECT_EQ(correctWord(L"alberta", dict, cfg).corrected, L"Alberta");
    EXPECT_EQ(correctWord(L"jersey", dict, cfg, false, L"new").corrected, L"Jersey");
    EXPECT_FALSE(correctWord(L"jersey", dict, cfg, false, L"basketball").didCorrect);

    // Countries, cities, languages, holidays
    EXPECT_EQ(correctWord(L"canada", dict, cfg).corrected, L"Canada");
    EXPECT_EQ(correctWord(L"toronto", dict, cfg).corrected, L"Toronto");
    EXPECT_EQ(correctWord(L"english", dict, cfg).corrected, L"English");
    EXPECT_EQ(correctWord(L"christmas", dict, cfg).corrected, L"Christmas");

    // Run-together with proper nouns
    EXPECT_EQ(correctWord(L"onmonday", dict, cfg).corrected, L"on Monday");
    EXPECT_EQ(correctWord(L"thisfriday", dict, cfg).corrected, L"this Friday");
}

TEST_F(Tier1Test, RestrainsOverCorrectionOnHumanNamesAndProperNouns) {
    const std::vector<std::wstring> names = {
        L"Lakshman", L"Priya", L"Arjun", L"Rohan", L"Ananya", L"Aarav", L"Karan",
        L"Nikhil", L"Zoya", L"Vansh", L"Tarek", L"Kira", L"Sora", L"Yara", L"Zain",
        L"Kaelen", L"Srinivas", L"Ramanathan", L"Branwen", L"Dante", L"Freya"
    };
    for (const auto& name : names) {
        auto res = correctWord(name, dict, cfg, /*isSentenceStart=*/false);
        EXPECT_FALSE(res.didCorrect) << "Mid-sentence proper name should not be mangled";
        EXPECT_EQ(res.corrected, name);
    }
}

TEST_F(Tier1Test, HandlesContextSensitiveShortFormsPossessivesHyphensAndCasing) {
    // Context-aware contraction disambiguation
    EXPECT_EQ(correctWord(L"id", dict, cfg, false, L"").corrected, L"I'd");
    EXPECT_FALSE(correctWord(L"ID", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"IM", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"id", dict, cfg, false, L"user").didCorrect);
    EXPECT_FALSE(correctWord(L"id", dict, cfg, false, L"apple").didCorrect);
    EXPECT_FALSE(correctWord(L"ill", dict, cfg, false, L"feel").didCorrect);
    EXPECT_FALSE(correctWord(L"lets", dict, cfg, false, L"it").didCorrect);
    EXPECT_EQ(correctWord(L"lets", dict, cfg, true, L"").corrected, L"Let's");

    // Workplace & chat short forms + version/tech tokens
    const std::vector<std::wstring> shortForms = {
        L"wfh", L"ooo", L"eod", L"eow", L"q1", L"q4", L"tldr", L"afaik", L"lmk", L"tysm",
        L"gpt4", L"llama3", L"utf8", L"sha256", L"arm64", L"k8s", L"b2b", L"step1", L"tier1",
        L"--release", L"-rf", L"#tag", L"@handle", L"worktree", L"codebase", L"subtask", L"precompute",
        L"useState", L"getUserName", L"handleClick", L"UndoStateMachine"
    };
    for (const auto& sf : shortForms) {
        auto res = correctWord(sf, dict, cfg);
        EXPECT_FALSE(res.didCorrect) << "Short form / tech token should stay untouched";
        EXPECT_EQ(res.corrected, sf);
    }

    // Possessives & hyphenated compounds
    EXPECT_EQ(correctWord(L"monday's", dict, cfg).corrected, L"Monday's");
    EXPECT_EQ(correctWord(L"california's", dict, cfg).corrected, L"California's");
    EXPECT_EQ(correctWord(L"tommorow's", dict, cfg).corrected, L"tomorrow's");
    EXPECT_FALSE(correctWord(L"Cofactor's", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"IBM's", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"co-op", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"on-device", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"lock-free", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"real-tiem", dict, cfg).corrected, L"real-time");
    EXPECT_EQ(correctWord(L"mid-december", dict, cfg).corrected, L"mid-December");

    // 3-letter sticky shift & inverted CapsLock
    EXPECT_EQ(correctWord(L"THe", dict, cfg).corrected, L"The");
    EXPECT_EQ(correctWord(L"ANd", dict, cfg).corrected, L"And");
    EXPECT_EQ(correctWord(L"YOu", dict, cfg).corrected, L"You");
    EXPECT_FALSE(correctWord(L"IDs", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"MHz", dict, cfg).didCorrect);
    EXPECT_EQ(correctWord(L"hELLO", dict, cfg).corrected, L"Hello");
    EXPECT_EQ(correctWord(L"tHIS", dict, cfg).corrected, L"This");
    EXPECT_FALSE(correctWord(L"mRNA", dict, cfg).didCorrect);
    EXPECT_FALSE(correctWord(L"eGPU", dict, cfg).didCorrect);
}






// Real misspellings, one "wrong right" pair per line. Changing a word into a different wrong word is worse than leaving
// it alone, so both are counted. Tighten the limits when the corrector improves; never loosen them.
struct Accuracy {
    int total = 0, fixed = 0, wrong = 0;
    std::string mistakes;
};
static Accuracy measure(const std::string& file, const SymSpellDict& dict, const AppConfig& cfg) {
    Accuracy a;
    std::ifstream in(std::string(INLINE_TEST_DATA) + "/" + file);
    for (std::string typed, want; in >> typed && std::getline(in >> std::ws, want);) {
        if (!want.empty() && want.back() == '\r') want.pop_back();
        const auto r = correctWord({typed.begin(), typed.end()}, dict, cfg);
        const std::string got(r.corrected.begin(), r.corrected.end());
        ++a.total;
        if (got == want) ++a.fixed;
        else if (r.didCorrect) {
            ++a.wrong;
            a.mistakes += typed + " -> " + got + " (" + want + ")\n";
        }
    }
    return a;
}
TEST_F(Tier1Test, RealMisspellingsAreFixedAndRarelyMadeWorse) {
    const Accuracy common = measure("common_misspellings.txt", dict, cfg);
    ASSERT_EQ(common.total, 373);
    EXPECT_GE(common.fixed, 356) << common.mistakes;
    EXPECT_LE(common.wrong, 4) << common.mistakes;
    const Accuracy more = measure("held_out_misspellings.txt", dict, cfg);
    ASSERT_EQ(more.total, 217);
    EXPECT_GE(more.fixed, 209) << more.mistakes;
    EXPECT_LE(more.wrong, 2) << more.mistakes;
}
TEST_F(Tier1Test, RespellsInsteadOfSplitting) {
    for (auto [typed, want] : {std::pair{L"allready", L"already"}, {L"belive", L"believe"}, {L"comand", L"command"},
                               {L"anounce", L"announce"}, {L"whereever", L"wherever"}, {L"unusuall", L"unusual"}}) {
        EXPECT_EQ(correctWord(typed, dict, cfg).corrected, want);
    }
    for (auto [typed, want] : {std::pair{L"ofthe", L"of the"}, {L"tobe", L"to be"}, {L"havebeen", L"have been"}, {L"alot", L"a lot"}}) {
        EXPECT_EQ(correctWord(typed, dict, cfg).corrected, want);
    }
}
TEST_F(Tier1Test, ShortWordsDoNotTurnIntoRareDoubledOnes) {
    EXPECT_EQ(correctWord(L"paty", dict, cfg).corrected, L"party");
    EXPECT_EQ(correctWord(L"setthe", dict, cfg).corrected, L"set the");
}

TEST_F(Tier1Test, NeverCorrectsAnythingIntoACrudeWord) {
    std::ifstream in("dictionaries/frequency_dictionary_en_82_765.txt");
    int crude = 0;
    for (std::string line; std::getline(in, line);) {
        const std::string s = line.substr(0, line.find(' '));
        const std::wstring w(s.begin(), s.end());
        if (!isCrudeWord(w)) continue;
        ++crude;
        EXPECT_EQ(correctWord(w, dict, cfg).corrected, w) << "typed on purpose, so left alone";
        for (size_t i = 0; i < w.size(); ++i) {
            std::wstring dropped = w, doubled = w, swapped = w;
            dropped.erase(i, 1);
            doubled.insert(i, 1, w[i]);
            if (i + 1 < w.size()) std::swap(swapped[i], swapped[i + 1]);
            for (const std::wstring& typed : {dropped, doubled, swapped}) {
                const auto r = correctWord(typed, dict, cfg);
                EXPECT_FALSE(typed != w && r.didCorrect && !isCrudeWord(typed) && containsCrudeWord(r.corrected)) << s;
            }
        }
    }
    EXPECT_GT(crude, 60);
}
TEST_F(Tier1Test, NeverSuggestsACrudeWord) {
    const NgramPredictor ngram(dict);
    std::ifstream in("dictionaries/frequency_dictionary_en_82_765.txt");
    int asked = 0, offered = 0;
    for (std::string line; std::getline(in, line) && asked < 60000;) {
        const std::string s = line.substr(0, line.find(' '));
        const std::wstring w(s.begin(), s.end());
        for (size_t cut = 0; cut <= std::min<size_t>(w.size(), 4); cut += 2) {
            const std::wstring partial = cut == 0 ? L"" : w.substr(0, cut);
            const auto p = ngram.predict({cut == 0 ? w : std::wstring(L"the")}, partial, AppConfig::PredictionLength::Verbose);
            ++asked;
            offered += p.text.empty() ? 0 : 1;
            ASSERT_FALSE(!p.text.empty() && containsCrudeWord(partial + p.text)) << s << " " << cut;
        }
    }
    EXPECT_GT(offered, 20000) << "suggestions should still work";
}
