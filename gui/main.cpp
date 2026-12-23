#include "core/config/config_json.h"
#include "core/reliability/privacy_logger.h"
#include "gui/main_tray_app.h"
#include "gui/permission_dialog.h"
#include "platform/platform_system.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QTimer>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#include "platform/win/win_common.h"
#endif

static bool loadInitialConfig(int& outPreviousOnboardingVersion) {
    const std::string path = getDefaultConfigPath();
    if (!std::filesystem::exists(path)) return false;
    std::ifstream in(path, std::ios::binary);
    if (in.is_open()) {
        const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        bool ok = false;
        AppConfig loaded = deserializeConfig(content, ok);
        if (ok) {
            outPreviousOnboardingVersion = loaded.onboardingVersion;
            if (migrateConfigIfNeeded(loaded)) saveConfigToFile(loaded, path);
            std::lock_guard<std::mutex> lock(configMutex);
            sharedConfig = loaded;
        }
    }
    return true;
}

// Two copies would both correct every word, so exactly one may run.
static bool isOnlyInstance() {
#ifdef _WIN32
    static UniqueHandle mutex(CreateMutexW(nullptr, TRUE, L"Local\\InlineSingleInstance"));
    return mutex.valid() && GetLastError() != ERROR_ALREADY_EXISTS;
#else
    static QLockFile lockFile(QDir::tempPath() + "/com.inline.mac.lock");
    lockFile.setStaleLockTime(0);
    return lockFile.tryLock();
#endif
}

int main(int argc, char* argv[]) {
    if (!isOnlyInstance()) {
        QFile trigger(MainTrayApp::showTriggerPath());
        if (trigger.open(QIODevice::WriteOnly)) trigger.write("1");
        std::cerr << "Inline is already running. Signaling active instance to show window." << std::endl;
        return 0;
    }
#ifdef __APPLE__
    disableAppNap();
#endif

    QApplication app(argc, argv);
    app.setApplicationName("Inline");
    app.setQuitOnLastWindowClosed(false);
    // Started by the system at login: stay out of the way.
    const bool background = app.arguments().contains("--background") || startedAtLogin();

    PrivacyLogger::instance().init("Inline");
    int previousOnboardingVersion = 3;
    const bool hasExistingConfig = loadInitialConfig(previousOnboardingVersion);

    MainTrayApp trayApp;
    trayApp.initEngine();

    QTimer::singleShot(0, [&]() {
        if (!hasExistingConfig || !PermissionDialog::areAllPermissionsGranted()) {
            trayApp.openWalkthrough();
        } else if (previousOnboardingVersion < 2) {
            PermissionDialog dlg(nullptr, PermissionDialog::kGhostTextSlide);
            dlg.exec();
        }
        if (!background || !hasExistingConfig) trayApp.openPreferences();
    });

    return app.exec();
}
