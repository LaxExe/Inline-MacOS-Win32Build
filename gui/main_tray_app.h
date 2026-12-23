#pragma once

#include "gui/settings_dialog.h"
#include "platform/platform_runtime.h"
#include <QAction>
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
    void openWalkthrough();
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
    void notify(const QString& title, const QString& text);
    void appendLog(const QString& msg);

    std::unique_ptr<PlatformRuntime> runtime_;
    std::unique_ptr<SettingsDialog> settingsDialog_;

    QSystemTrayIcon* trayIcon_ = nullptr;
    QMenu* trayMenu_ = nullptr;
    QAction* statusAction_ = nullptr;
    QAction* pauseAction_ = nullptr;
    QAction* sentenceToggleAction_ = nullptr;
    QAction* ghostToggleAction_ = nullptr;
    QAction* addWordAction_ = nullptr;

    QTimer* housekeepingTimer_ = nullptr;
    std::string pushedConfig_;
    bool lastKnownDarkMode_ = false;
    bool addingWord_ = false;
    uint32_t addWordHotkeyId_ = 0;
    uint32_t addWordAliasHotkeyId_ = 0;
};
