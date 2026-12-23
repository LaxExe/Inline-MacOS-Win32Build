#pragma once

#include <functional>
#include <string>
#include <vector>

enum class PermissionAction {
    PromptInputMonitoring,
    PromptAccessibility,
    Proceed,
    DirectToInputMonitoringSettings,
    DirectToAccessibilitySettings
};

PermissionAction decidePermissionAction(bool inputMonitoringGranted, bool accessibilityGranted, bool isFirstRun);

bool checkInputMonitoringPermission();
bool checkAccessibilityPermission(bool prompt);
void requestInputMonitoringPermission();
void openInputMonitoringSettings();
void openAccessibilitySettings();
void setLiveEventTapAttached(bool attached);
bool isLiveEventTapAttached();
void bringAppToFront();
void disableAppNap();
bool isSystemInDarkMode();
void registerAppearanceNotifications(std::function<void()> callback);
void registerAppReopenCallback(std::function<void()> callback);
struct PassiveMonitorCallbacks {
    std::function<void()> onMouseButton; // press or release: the caret may be anywhere now
    std::function<void()> onScroll;      // moves the page, not the caret
    std::function<void()> onAppSwitch;
};
void registerPassiveMonitors(PassiveMonitorCallbacks callbacks);
bool isFrontmostAppExcluded(const std::vector<std::string>& disabledApps);
void updateNativeStatusBarIcon(bool active, int themeOverride = 0);
std::string getSelectedTextFromFrontmostApp();
bool replaceSelectedTextInFrontmostApp(const std::string& newText);

struct InstalledAppInfo {
    std::string displayName;
    std::string bundleId;
    std::string appPath;
    bool isDeveloperApp = false;
};

void setNativeWindowAppearance(void* nsViewPtr, bool dark);
std::vector<InstalledAppInfo> enumerateInstalledApps();
bool resolveAppBundleInfo(const std::string& appPath, InstalledAppInfo& outInfo);

void lastOtherApp(std::string& id, std::string& name); // most recent frontmost app that is not Inline
bool startedAtLogin();            // launched by macOS while the user was logging in, not by the user
bool systemAutocorrectIsOn();     // macOS would "correct" words that Inline deliberately left alone
void openSystemAutocorrectSettings();

// Uninstalling. The app goes to the Trash, never straight to deletion, so it can be put back.
bool canUninstall(std::string& whyNot);
bool uninstallApplication(bool deleteData, std::string& problem);
void restartApplication(); // starts a fresh copy that waits for this one to quit
