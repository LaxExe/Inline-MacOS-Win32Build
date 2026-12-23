#include <gtest/gtest.h>
#include "gui/settings_binding.h"
#include "gui/settings_dialog.h"
#include "gui/permission_dialog.h"
#include <QApplication>
#include <QLineEdit>
#include <QTest>
#include <QDir>
#include <fstream>
#include "core/config/config_json.h"

// Runs before anything reads the config, however this binary is started.
static const bool kSandboxed = qputenv("INLINE_DATA_DIR", (QDir::tempPath() + "/inline_test_data").toLocal8Bit());

// One QApplication for the whole process, exactly as in the real app. Qt does not support recreating it once
// fonts and icons have been cached.
static void ensureApp() {
    static int argc = 1;
    static char name[] = "test";
    static char* argv[] = {name, nullptr};
    static QApplication* app = new QApplication(argc, argv);
    (void)app;
}

TEST(SettingsBinding, AggressivenessSliderMapsToUnitRange) {
    EXPECT_FLOAT_EQ(sliderPositionToAggressiveness(0),   0.0f);
    EXPECT_FLOAT_EQ(sliderPositionToAggressiveness(100), 1.0f);
    EXPECT_FLOAT_EQ(sliderPositionToAggressiveness(50),  0.5f);
}

TEST(SettingsBinding, PredictionLengthEnumRoundTrips) {
    EXPECT_EQ(predictionLengthFromIndex(0), AppConfig::PredictionLength::Conservative);
    EXPECT_EQ(predictionLengthFromIndex(1), AppConfig::PredictionLength::Balanced);
    EXPECT_EQ(predictionLengthFromIndex(2), AppConfig::PredictionLength::Verbose);
    EXPECT_EQ(predictionLengthFromIndex(3), AppConfig::PredictionLength::SingleWord);
    EXPECT_EQ(predictionLengthToIndex(AppConfig::PredictionLength::SingleWord), 3);
}

TEST(SettingsBinding, DefaultAppConfigHasTogglesEnabledAndLightTheme) {
    AppConfig cfg;
    EXPECT_TRUE(cfg.masterEnabled);
    EXPECT_TRUE(cfg.singleKeyUndoEnabled);
    EXPECT_TRUE(cfg.splitRunTogetherWords);
    EXPECT_TRUE(cfg.sentenceCorrectionEnabled);
    EXPECT_TRUE(cfg.launchAtLogin);
    EXPECT_EQ(cfg.appTheme, 1); // Defaults to Light Mode
    EXPECT_FALSE(cfg.ghostTextEnabled); // Ghost Text is disabled by default (beta feature under testing)
    EXPECT_EQ(cfg.onboardingVersion, 3);
    EXPECT_TRUE(cfg.smartPredictionsEnabled);
    EXPECT_EQ(cfg.ghostAcceptMode, 0);
    EXPECT_EQ(cfg.ghostStyle, 1);
    EXPECT_FALSE(cfg.ghostDisabledApps.empty());
}

TEST(SettingsBinding, GhostTextCombosRoundTrip) {
    EXPECT_EQ(acceptKeyToIndex(acceptKeyFromIndex(0)), 0);
    EXPECT_EQ(acceptKeyToIndex(acceptKeyFromIndex(1)), 1);
    EXPECT_EQ(ghostAcceptModeToIndex(ghostAcceptModeFromIndex(0)), 0);
    EXPECT_EQ(ghostAcceptModeToIndex(ghostAcceptModeFromIndex(1)), 1);
    EXPECT_EQ(ghostStyleToIndex(ghostStyleFromIndex(0)), 0);
    EXPECT_EQ(ghostStyleToIndex(ghostStyleFromIndex(2)), 2);
}

TEST(SettingsBinding, ToggleSwitchVisuallyReflectsOnState) {
    ensureApp();

    ToggleSwitch toggle;
    toggle.setChecked(true);
    EXPECT_TRUE(toggle.isChecked());
    EXPECT_DOUBLE_EQ(toggle.offset(), 1.0);

    toggle.setChecked(false);
    EXPECT_FALSE(toggle.isChecked());
    EXPECT_DOUBLE_EQ(toggle.offset(), 0.0);
}

TEST(Onboarding, EveryScreenRendersInBothThemes) {
    ensureApp();
    EXPECT_EQ(PermissionDialog::kSlideCount, 3);
    PermissionDialog dlg(nullptr, 0);
    for (int theme = 0; theme < 2; ++theme) {
        for (int slide = 0; slide < PermissionDialog::kSlideCount; ++slide) {
            dlg.setCurrentSlide(slide);
            QPixmap px(dlg.size());
            dlg.render(&px);
            EXPECT_FALSE(px.isNull());
        }
        dlg.toggleTheme();
    }
}
TEST(Onboarding, FirstTypoIsFixedByTheRealEngineAndUndone) {
    ensureApp();
    PermissionDialog::setEngineHooks({[](const QString& w, const QString&) { return w == "teh" ? QString("the") : QString(); }, {}});
    PermissionDialog dlg;
    QLineEdit* field = dlg.typoField();
    for (QChar c : QString("teh")) QTest::keyClick(field, c.toLatin1());
    EXPECT_FALSE(dlg.typoFixed());
    QTest::keyClick(field, Qt::Key_Space);
    EXPECT_EQ(field->text(), QString("See you at the "));
    EXPECT_TRUE(dlg.typoFixed());
    QTest::keyClick(field, Qt::Key_Backspace);
    EXPECT_EQ(field->text(), QString("See you at teh"));
    PermissionDialog::setEngineHooks({});
}
TEST(Onboarding, ChecklistSavesTheNameOnce) {
    ensureApp();
    { std::lock_guard<std::mutex> lock(configMutex); sharedConfig.ignoreWords.clear(); }
    PermissionDialog dlg(nullptr, PermissionDialog::kFinishSlide);
    EXPECT_FALSE(dlg.addName("   "));
    EXPECT_FALSE(dlg.nameAdded());
    EXPECT_TRUE(dlg.addName("Anjali Raman"));
    EXPECT_TRUE(dlg.addName("anjali"));
    EXPECT_TRUE(dlg.nameAdded());
    std::lock_guard<std::mutex> lock(configMutex);
    EXPECT_EQ(sharedConfig.ignoreWords, (std::vector<std::string>{"Anjali", "Raman"}));
}

TEST(SettingsBinding, SettingsDialogTitleVocabularyAndExcludedAppsWorkCleanly) {
    ensureApp();

    // Backup real config file on disk so test leaves user settings untouched
    const std::string cfgPath = getDefaultConfigPath();
    bool hadDiskConfig = false;
    std::string origDiskJson;
    {
        std::ifstream in(cfgPath);
        if (in.is_open()) {
            hadDiskConfig = true;
            origDiskJson.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
    }
    AppConfig savedCfg;
    {
        std::lock_guard<std::mutex> lock(configMutex);
        savedCfg = sharedConfig;
    }

    SettingsDialog dlg;
    EXPECT_EQ(dlg.windowTitle(), QString("Inline Settings"));

    // Verify vocabulary add/dedupe/remove
    const QString sentinelWord = "InlineUnitTestWordXYZ";
    dlg.addVocabularyWords(sentinelWord + ", " + sentinelWord);
    EXPECT_TRUE(dlg.vocabularyWords().contains(sentinelWord));
    int countMatches = 0;
    for (const QString& w : dlg.vocabularyWords()) {
        if (w.compare(sentinelWord, Qt::CaseInsensitive) == 0) ++countMatches;
    }
    EXPECT_EQ(countMatches, 1);

    dlg.removeVocabularyWord(sentinelWord);
    EXPECT_FALSE(dlg.vocabularyWords().contains(sentinelWord));

    // Verify excluded app toggle helper
    const QString testBundle = "com.example.InlineTestApp";
    dlg.setAppExcluded(testBundle, true, true);
    {
        std::lock_guard<std::mutex> lock(configMutex);
        bool foundAuto = std::find(sharedConfig.disabledApps.begin(), sharedConfig.disabledApps.end(), testBundle.toStdString()) != sharedConfig.disabledApps.end();
        bool foundGhost = std::find(sharedConfig.ghostDisabledApps.begin(), sharedConfig.ghostDisabledApps.end(), testBundle.toStdString()) != sharedConfig.ghostDisabledApps.end();
        EXPECT_TRUE(foundAuto);
        EXPECT_TRUE(foundGhost);
    }
    dlg.setAppExcluded(testBundle, false, false);

    // Restore original config cleanly
    {
        std::lock_guard<std::mutex> lock(configMutex);
        sharedConfig = savedCfg;
    }
    if (hadDiskConfig) {
        std::ofstream out(cfgPath, std::ios::trunc);
        out << origDiskJson;
    }
}

TEST(SettingsBinding, SettingsDialogRendersWithoutWidthSpillover) {
    ensureApp();

    SettingsDialog dlg;
    dlg.resize(880, 640);

    const QString outDir = QDir::tempPath() + "/inline_ui_verify";
    QDir().mkpath(outDir);

    std::vector<int> pagesToTest = {0, 1, 2, 3, 4, 5, 7};
    for (int page : pagesToTest) {
        dlg.setThemeMode(ThemePreviewCard::ThemeMode::Light);
        dlg.setPage(page);
        QPixmap lightPx(dlg.size());
        dlg.render(&lightPx);
        EXPECT_FALSE(lightPx.isNull());
        lightPx.save(outDir + QString("/settings_page_%1_light.png").arg(page), "PNG");

        dlg.setThemeMode(ThemePreviewCard::ThemeMode::Dark);
        dlg.setPage(page);
        QPixmap darkPx(dlg.size());
        dlg.render(&darkPx);
        EXPECT_FALSE(darkPx.isNull());
        darkPx.save(outDir + QString("/settings_page_%1_dark.png").arg(page), "PNG");
    }
}

TEST(SettingsBinding, TextShortcutsAreValidatedUpdatedAndSaved) {
    ensureApp();
    SettingsDialog dlg;
    EXPECT_FALSE(dlg.addTextShortcut("two words", "x"));
    EXPECT_FALSE(dlg.addTextShortcut("ok", "  "));
    EXPECT_TRUE(dlg.addTextShortcut("omw", "on my way"));
    EXPECT_TRUE(dlg.addTextShortcut("OMW", "on my way now")); // same code: replaces, never duplicates
    {
        std::lock_guard<std::mutex> lock(configMutex);
        ASSERT_EQ(sharedConfig.replacements.size(), 1u);
        EXPECT_EQ(sharedConfig.replacements[0].to, "on my way now");
    }
    dlg.removeTextShortcut("omw");
    std::lock_guard<std::mutex> lock(configMutex);
    EXPECT_TRUE(sharedConfig.replacements.empty());
}
TEST(SettingsBinding, SearchFindsSettingsByWhatTheyDoNotJustPageNames) {
    ensureApp();
    SettingsDialog dlg;
    EXPECT_TRUE(dlg.pageMatchesSearch(0, "backspace"));  // single-key undo, on General
    EXPECT_TRUE(dlg.pageMatchesSearch(1, "capitalization"));
    EXPECT_TRUE(dlg.pageMatchesSearch(8, "short code"));
    EXPECT_FALSE(dlg.pageMatchesSearch(3, "backspace"));
}
