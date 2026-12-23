#pragma once

#include <QDialog>
#include <QAbstractButton>
#include <QPropertyAnimation>
#include <QStackedWidget>
#include <QListWidget>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QLayout>
#include <QShowEvent>
#include <QIcon>
#include <vector>
#include <string>
#include "core/config/app_config.h"

enum class IconType {
    Gear,
    Grid,
    Display,
    Book,
    Shield,
    Terminal,
    Lock,
    Laptop,
    Globe,
    Bolt,
    Undo,
    Message,
    TextCase,
    WordSplit,
    Tag,
    Gauge,
    Ruler,
    MenuBar,
    Accessibility,
    Keyboard,
    Activity,
    Database,
    GhostText
};

// Modern iOS/macOS Pill-Style Toggle Switch (theme-aware, standard or compact)
class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(qreal offset READ offset WRITE setOffset)
public:
    explicit ToggleSwitch(QWidget* parent = nullptr, bool compact = false);
    QSize sizeHint() const override { return compact_ ? QSize(38, 22) : QSize(44, 24); }

    qreal offset() const { return offset_; }
    void setOffset(qreal o) { offset_ = o; update(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    void nextCheckState() override;
    void checkStateSet() override;

private:
    bool compact_ = false;
    qreal offset_ = 0.0;
    QPropertyAnimation* anim_ = nullptr;
};

// Polished QComboBox with custom vector chevron & seamless dark/light popup framing
class InlineComboBox : public QComboBox {
    Q_OBJECT
public:
    explicit InlineComboBox(QWidget* parent = nullptr);
    void showPopup() override;

protected:
    void paintEvent(QPaintEvent* event) override;
};

// Responsive tag-cloud flow layout for Custom Vocabulary chips
class InlineFlowLayout : public QLayout {
public:
    explicit InlineFlowLayout(QWidget* parent = nullptr, int margin = 0, int hSpacing = 8, int vSpacing = 8);
    ~InlineFlowLayout() override;

    void addItem(QLayoutItem* item) override;
    int horizontalSpacing() const { return hSpace_; }
    int verticalSpacing() const { return vSpace_; }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    int count() const override { return static_cast<int>(itemList_.size()); }
    QLayoutItem* itemAt(int index) const override;
    QSize minimumSize() const override;
    void setGeometry(const QRect& rect) override;
    QSize sizeHint() const override;
    QLayoutItem* takeAt(int index) override;

private:
    int doLayout(const QRect& rect, bool testOnly) const;

    std::vector<QLayoutItem*> itemList_;
    int hSpace_ = 8;
    int vSpace_ = 8;
};

// Modern Theme Selection Preview Box (System / Light / Dark)
class ThemePreviewCard : public QWidget {
    Q_OBJECT
public:
    enum class ThemeMode { System, Light, Dark };
    explicit ThemePreviewCard(ThemeMode mode, const QString& label, QWidget* parent = nullptr);

    bool isSelected() const { return selected_; }
    void setSelected(bool s);

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    ThemeMode mode_;
    QString label_;
    bool selected_ = false;
};

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget* parent = nullptr);
    ~SettingsDialog() override = default;

    void loadFromConfig();
    void saveToConfig();
    void updateStatusInfo(bool hookRunning, size_t dictWords);
    void updatePredictorInfo(bool modelAvailable, bool helperRunning, bool circuitTripped, bool lowPower, int64_t latencyMs);
    bool isDarkTheme() const { return isDarkTheme_; }
    void setPage(int index);
    void setThemeMode(ThemePreviewCard::ThemeMode mode) { applyTheme(mode); }

    // Programmatic helpers (also used by unit tests)
    void addVocabularyWords(const QString& rawInput);
    void removeVocabularyWord(const QString& word);
    QStringList vocabularyWords() const { return vocabularyWords_; }
    bool addTextShortcut(const QString& trigger, const QString& text); // false if the trigger can never be typed
    void removeTextShortcut(const QString& trigger);
    void updateStats(quint64 today, quint64 week, quint64 total);
    void followSystemTheme(); // no effect unless the theme is set to System
    bool pageMatchesSearch(int page, const QString& query) const;
    void setAppExcluded(const QString& bundleId, bool excludeAutocorrect, bool excludeGhostText);

signals:
    void configChanged();
    void deleteDataRequested();                  // already confirmed by the user
    void uninstallRequested(bool alsoDeleteData); // already confirmed by the user

public slots:
    void appendLog(const QString& msg);
    void refreshPermissions();
    void openWizard();

protected:
    void showEvent(QShowEvent* event) override;

private slots:
    void onSidebarItemChanged(int index);
    void onSearchFilterChanged(const QString& query);
    void onThemeSelected(ThemePreviewCard::ThemeMode mode);
    void onOpenAccessibilitySettings();
    void onOpenInputMonitoringSettings();
    void onAddVocabularyClicked();
    void onClearVocabularyClicked();
    void onBrowseAppToExclude();
    void onAddShortcutClicked();
    void onExportSettings();
    void onImportSettings();
    void onDeleteDataClicked();
    void onUninstallClicked();

private:
    enum class BadgeTone { Success, Info, Danger, Neutral };
    enum class AppFilterMode { All, Excluded, Developer };

    struct AppListEntry {
        QString displayName;
        QString bundleId;
        QString appPath;
        bool isDeveloperApp = false;
    };

    void applyTheme(ThemePreviewCard::ThemeMode mode = ThemePreviewCard::ThemeMode::Light);
    void applyStatusBadgeStyle(QLabel* label, BadgeTone tone);
    void refreshDynamicBadgeStyles();
    void rebuildVocabularyChips();
    void rebuildShortcutRows();
    void refreshInstalledAppsList();
    void rebuildExcludedAppsRows();
    void syncManualExcludedEditorsFromState();
    void syncExcludedStateFromManualEditors();
    void updateExcludedSummaryLabel();
    void updateAppFilterButtonStates();

    ThemePreviewCard::ThemeMode currentTheme_ = ThemePreviewCard::ThemeMode::Light;
    bool isDarkTheme_ = false;
    bool isLoadingConfig_ = false;
    bool isSyncingManualApps_ = false;

    // Navigation & Layout
    QLabel* sidebarLogoLabel_ = nullptr;
    QLabel* typingEngineLogoLabel_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QListWidget* sidebarList_ = nullptr;
    QStackedWidget* pageStack_ = nullptr;

    // Page 0: General Controls
    ToggleSwitch* launchAtLoginToggle_ = nullptr;
    QComboBox* languageCombo_ = nullptr;
    ToggleSwitch* masterEnabledToggle_ = nullptr;
    ToggleSwitch* singleKeyUndoToggle_ = nullptr;

    QLabel* statTodayLabel_ = nullptr;
    QLabel* statWeekLabel_ = nullptr;
    QLabel* statTotalLabel_ = nullptr;

    // Page 1: Typing Engine
    ToggleSwitch* learnFromUndoToggle_ = nullptr;
    ToggleSwitch* sentenceCorrectionToggle_ = nullptr;
    ToggleSwitch* runTogetherToggle_ = nullptr;
    QComboBox* sensitivityCombo_ = nullptr;
    QComboBox* editDistanceCombo_ = nullptr;
    QComboBox* addWordHotkeyCombo_ = nullptr;
    QLabel* engineArchBadge_ = nullptr;
    QLabel* slangProtectedBadge_ = nullptr;

    // Page 2: Ghost Text
    ToggleSwitch* ghostEnabledToggle_ = nullptr;
    QComboBox* acceptKeyCombo_ = nullptr;
    QComboBox* acceptModeCombo_ = nullptr;
    QComboBox* predictionLengthCombo_ = nullptr;
    QComboBox* ghostStyleCombo_ = nullptr;
    ToggleSwitch* smartPredictionsToggle_ = nullptr;
    QLabel* llmStatusBadge_ = nullptr;
    QLabel* llmLatencyBadge_ = nullptr;
    BadgeTone llmStatusTone_ = BadgeTone::Success;

    // Page 3: Appearance
    ThemePreviewCard* systemThemeCard_ = nullptr;
    ThemePreviewCard* lightThemeCard_ = nullptr;
    ThemePreviewCard* darkThemeCard_ = nullptr;

    // Page 4: Vocabulary & Slang
    QStringList vocabularyWords_;
    QLineEdit* vocabInputEdit_ = nullptr;
    QLineEdit* vocabFilterEdit_ = nullptr;
    QLabel* vocabCountBadge_ = nullptr;
    QPushButton* vocabClearBtn_ = nullptr;
    QWidget* vocabChipsHost_ = nullptr;
    InlineFlowLayout* vocabFlowLayout_ = nullptr;
    QLabel* vocabEmptyLabel_ = nullptr;

    // Page 8: Text Shortcuts
    std::vector<TextReplacement> replacements_;
    QLineEdit* shortcutTriggerEdit_ = nullptr;
    QLineEdit* shortcutTextEdit_ = nullptr;
    QLabel* shortcutHintLabel_ = nullptr;
    QWidget* shortcutListHost_ = nullptr;

    // Page 5: Excluded Applications
    std::vector<AppListEntry> discoveredApps_;
    std::vector<std::string> disabledAppsList_;
    std::vector<std::string> ghostDisabledAppsList_;
    AppFilterMode appFilterMode_ = AppFilterMode::All;
    QLineEdit* appSearchEdit_ = nullptr;
    QPushButton* appFilterAllBtn_ = nullptr;
    QPushButton* appFilterExcludedBtn_ = nullptr;
    QPushButton* appFilterDevBtn_ = nullptr;
    QLabel* excludedSummaryBadge_ = nullptr;
    QWidget* appListContainer_ = nullptr;
    QWidget* manualAppsDrawer_ = nullptr;
    QPushButton* manualAppsToggleBtn_ = nullptr;
    QPlainTextEdit* disabledAppsEdit_ = nullptr;
    QPlainTextEdit* ghostDisabledAppsEdit_ = nullptr;

    // Page 6: Playground
    QLineEdit* testInputEdit_ = nullptr;
    QPlainTextEdit* liveLogEdit_ = nullptr;

    // Page 7: Permissions & Health
    QLabel* axStatusBadge_ = nullptr;
    QPushButton* axActionBtn_ = nullptr;
    QLabel* imStatusBadge_ = nullptr;
    QPushButton* imActionBtn_ = nullptr;
    QLabel* engineStatusBadge_ = nullptr;
    QLabel* conflictBadge_ = nullptr;
    QPushButton* conflictBtn_ = nullptr;
    QLabel* dictCountBadge_ = nullptr;
    QLabel* predictorHealthBadge_ = nullptr;
    bool axGranted_ = false;
    bool imGranted_ = false;

    QTimer* refreshTimer_ = nullptr;
    bool statusInfoInitialized_ = false;
    bool hookRunning_ = false;
    size_t dictWords_ = 0;

    void setupUi();
    void buildSidebar();

    QWidget* createGeneralPage();
    QWidget* createTypingEnginePage();
    QWidget* createFeaturesPage() { return createTypingEnginePage(); }
    QWidget* createGhostTextPage();
    QWidget* createAppearancePage();
    QWidget* createVocabularyPage();
    QWidget* createShortcutsPage();
    QWidget* createExcludedAppsPage();
    QWidget* createPlaygroundPage();
    QWidget* createPermissionsPage();

    QWidget* createSettingCard();
    QWidget* createSettingRow(IconType icon, const QString& title, const QString& subtitle, QWidget* controlWidget, bool isLast = false);

    static QPixmap renderInlineLogoPixmap(int size, bool dark);
    static QIcon renderVectorIcon(IconType type, const QColor& color, int size = 18);
    static QWidget* createIconBadge(IconType type);
};
