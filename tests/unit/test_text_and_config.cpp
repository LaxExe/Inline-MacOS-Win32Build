#include <gtest/gtest.h>
#include "core/config/config_json.h"
#include "core/platform/user_data.h"
#include "core/stats/usage_stats.h"
#include "core/text/chars.h"
#include "core/text/utf.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>

TEST(Utf, RoundTripsEveryPlane) {
    const std::string s = "plain caf\xC3\xA9 \xE2\x80\x99 \xF0\x9D\x84\x9E end";
    EXPECT_EQ(wideToUtf8(utf8ToWide(s)), s);
}
TEST(Utf, SurvivesTruncatedAndInvalidInput) {
    EXPECT_EQ(utf8ToWide("a\xE2\x80"), L"a");
    EXPECT_EQ(utf8ToWide("a\xFF" "b"), L"ab");
}
TEST(Chars, AccentedLettersMapCaseWithoutALocale) {
    EXPECT_TRUE(chars::isAlpha(L'\u00E9'));
    EXPECT_EQ(chars::toLower(L'A'), L'a');
    EXPECT_FALSE(chars::isAlpha(L'3'));
}
TEST(Config, RoundTripsAwkwardStrings) {
    AppConfig cfg;
    cfg.ignoreWords = {"C:\\Program Files\\x", "say \"hi\"", "a]b", "ignoreWords", "tab\there", "na\xC3\xAFve"};
    cfg.disabledApps = {"code.exe"};
    cfg.masterEnabled = false;
    bool ok = false;
    AppConfig once = deserializeConfig(serializeConfig(cfg), ok);
    AppConfig twice = deserializeConfig(serializeConfig(once), ok);
    EXPECT_TRUE(ok);
    EXPECT_EQ(twice.ignoreWords, cfg.ignoreWords);
    EXPECT_EQ(twice.disabledApps, cfg.disabledApps);
    EXPECT_FALSE(twice.masterEnabled);
}
TEST(Config, HandlesThousandsOfWords) {
    AppConfig cfg;
    for (int i = 0; i < 20000; ++i) cfg.ignoreWords.push_back("word" + std::to_string(i));
    bool ok = false;
    EXPECT_EQ(deserializeConfig(serializeConfig(cfg), ok).ignoreWords.size(), 20000u);
}
TEST(Config, TruncatedFileKeepsDefaults) {
    bool ok = true;
    const AppConfig cfg = deserializeConfig("{\"masterEnabled\": false, \"ignoreWords\": [\"abc\", \"de}", ok);
    EXPECT_TRUE(cfg.ignoreWords.empty());
}
TEST(Config, SavingReplacesTheFileAtomically) {
    const auto dir = std::filesystem::temp_directory_path() / "inline_cfg_test";
    const std::string path = (dir / "config.json").string();
    AppConfig cfg;
    cfg.ignoreWords = {"one"};
    ASSERT_TRUE(saveConfigToFile(cfg, path));
    cfg.ignoreWords = {"two"};
    ASSERT_TRUE(saveConfigToFile(cfg, path));
    std::ifstream in(path);
    const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    bool ok = false;
    EXPECT_EQ(deserializeConfig(body, ok).ignoreWords, std::vector<std::string>{"two"});
    EXPECT_FALSE(std::filesystem::exists(path + ".tmp"));
    in.close();
    std::filesystem::remove_all(dir);
}

TEST(Config, TextShortcutsRoundTrip) {
    AppConfig cfg;
    cfg.replacements = {{"omw", "on my way, \"soon\""}, {"shrug", "\\_(o)_/"}};
    cfg.learnFromUndo = false;
    bool ok = false;
    const AppConfig back = deserializeConfig(serializeConfig(cfg), ok);
    EXPECT_EQ(back.replacements, cfg.replacements);
    EXPECT_FALSE(back.learnFromUndo);
}
TEST(Stats, CountsByDayAndSurvivesSaving) {
    UsageStats s;
    s.add(100, 5);
    s.add(103, 2);
    s.add(103, 1);
    s.add(140, 4); // more than a month later: old days drop out, the total stays
    const UsageStats back = UsageStats::parse(s.serialize());
    EXPECT_EQ(back.onDay(140), 4u);
    EXPECT_EQ(back.onDay(103), 0u);
    EXPECT_EQ(back.lastSevenDays(140), 4u);
    EXPECT_EQ(back.total(), 12u);
    EXPECT_EQ(UsageStats::parse("garbage").total(), 0u);
}

TEST(UserData, DeletesEverythingWeWroteAndNothingElse) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "inline_delete_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "logs");
#ifdef _WIN32
    _putenv_s("INLINE_DATA_DIR", dir.string().c_str());
#else
    setenv("INLINE_DATA_DIR", dir.string().c_str(), 1);
#endif
    for (const auto& f : userDataFiles()) std::ofstream(f) << "x";
    std::ofstream(dir / "notes-i-put-here.txt") << "mine";
    EXPECT_TRUE(deleteUserData().empty());
    for (const auto& f : userDataFiles()) EXPECT_FALSE(fs::exists(f)) << f;
    EXPECT_TRUE(fs::exists(dir / "notes-i-put-here.txt"));
    fs::remove(dir / "notes-i-put-here.txt");
    EXPECT_TRUE(deleteUserData().empty()) << "deleting twice is fine";
    EXPECT_FALSE(fs::exists(dir)) << "empty folders go too";
#ifdef _WIN32
    _putenv_s("INLINE_DATA_DIR", "");
#else
    unsetenv("INLINE_DATA_DIR");
#endif
}
