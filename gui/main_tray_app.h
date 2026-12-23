#pragma once

#include "core/stats/usage_stats.h"
#include "gui/settings_dialog.h"
#include "platform/platform_runtime.h"
#include <QAction>
#include <QDateTime>
#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>
#include <QTimer>
#include <memory>
#include <string>

// The menu bar / system tray app: owns the platform runtime and turns user actions into engine calls.
// All typing behaviour lives in core/engine/typing_engine.
class MainTrayApp : public QObject {
    Q_OBJECT
public:
    explicit MainTrayApp(QObject* parent = nullptr);
    ~MainTrayApp() override;

    bool initEngine();
    void updateTrayIcon();
    static QString showTriggerPath(); // a second launch creates this file to ask us to open Settings

public slots:
    void toggleMasterEnabled();
    void toggleSentenceCorrection();
    void toggleGhostText();
    void addSelectedWordToKnownWords();
    void openPreferences();
    void openPermissions();
    void openWalkthrough(bool straightToPermissions = false);
    void clearAllBuffers();
    void quitApp();

private:
    void setupTray();
    void rebindAddWordHotkey();
    void onHousekeeping();
    void onTrayActivated(QSystemTrayIcon::ActivationReason reason);
    void toggleSetting(bool AppConfig::*field);
    void pushConfig();
    void finishAddingWord(const std::string& rawSelected);
    QStringList addKnownWords(const QStringList& words); // returns the ones that were new
    void refreshMenu();
    void pauseFor(qint64 seconds); // 0 = resume
    bool isTimedPause() const { return pausedUntil_.isValid() && QDateTime::currentDateTime() < pausedUntil_; }
    void toggleCurrentApp();
    void deleteDataAndRestart();
    void uninstall(bool alsoDeleteData);
    void stopWriting(); // nothing may recreate the files we are about to delete
    void countCorrections(bool saveNow);
    void notify(const QString& title, const QString& text);
    void appendLog(const QString& msg);

    std::unique_ptr<PlatformRuntime> runtime_;
    std::unique_ptr<SettingsDialog> settingsDialog_;

    QSystemTrayIcon* trayIcon_ = nullptr;
    QMenu* trayMenu_ = nullptr;
    QAction* statusAction_ = nullptr;
    QAction* conflictAction_ = nullptr;
    QAction* resumeAction_ = nullptr;
    QMenu* pauseMenu_ = nullptr;
    QAction* currentAppAction_ = nullptr;
    QAction* sentenceToggleAction_ = nullptr;
    QAction* ghostToggleAction_ = nullptr;
    QMenu* recentMenu_ = nullptr;
    QAction* addWordAction_ = nullptr;
    std::string menuAppId_;

    QDateTime pausedUntil_;
    UsageStats stats_;
    uint64_t countedCorrections_ = 0;
    int secondsSinceStatsSave_ = 0;
    bool statsDirty_ = false;
    bool writingStopped_ = false;

    QTimer* housekeepingTimer_ = nullptr;
    std::string pushedConfig_;
    bool lastKnownDarkMode_ = false;
    bool addingWord_ = false;
    uint32_t addWordHotkeyId_ = 0;
    uint32_t addWordAliasHotkeyId_ = 0;
};
