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
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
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
    static UniqueHandle mutex;
    if (mutex.valid()) return true;
    UniqueHandle attempt(CreateMutexW(nullptr, TRUE, L"Local\\InlineSingleInstance"));
    if (!attempt.valid() || GetLastError() == ERROR_ALREADY_EXISTS) return false; // let go, so the next try is honest
    mutex = std::move(attempt);
    return true;
#else
    static QLockFile lockFile(QDir::tempPath() + "/com.inline.mac.lock");
    lockFile.setStaleLockTime(0);
    return lockFile.isLocked() || lockFile.tryLock(0);
#endif
}

static bool hasArgument(int argc, char* argv[], const char* name) {
    for (int i = 1; i < argc; ++i) if (std::strcmp(argv[i], name) == 0) return true;
    return false;
}

// "Inline --uninstall [--delete-data]" removes the app without opening it, for scripts and managed computers.
static int uninstallFromCommandLine(bool deleteData) {
    std::string problem;
    if (uninstallApplication(deleteData, problem)) return 0;
    std::cerr << problem << std::endl;
    return 1;
}

int main(int argc, char* argv[]) {
    bool alone = isOnlyInstance();
    if (hasArgument(argc, argv, "--restarted")) { // the copy that started us is still closing
        for (int i = 0; i < 100 && !alone; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            alone = isOnlyInstance();
        }
    }
    if (hasArgument(argc, argv, "--uninstall")) {
        if (alone) return uninstallFromCommandLine(hasArgument(argc, argv, "--delete-data"));
        std::cerr << "Quit Inline first, then run this again." << std::endl;
        return 1;
    }
    if (!alone) {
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
            trayApp.openWalkthrough(hasExistingConfig); // setup ends with "Start typing", not with another window
        } else if (!background) {
            trayApp.openPreferences();
        }
    });

    return app.exec();
}
