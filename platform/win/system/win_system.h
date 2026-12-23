#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Windows counterparts of the helpers in platform/mac/permissions.h, with the same names and meaning so shared UI
// code calls them without caring which platform it is on.

struct InstalledAppInfo {
    std::string displayName;
    std::string bundleId; // executable name, e.g. "winword.exe"
    std::string appPath;
    bool isDeveloperApp = false;
};

void bringAppToFront();
bool isSystemInDarkMode();  // taskbar and tray
bool isAppsThemeDark();     // application windows
void setNativeWindowAppearance(void* hwnd, bool dark);

std::vector<InstalledAppInfo> enumerateInstalledApps();
bool resolveAppBundleInfo(const std::string& exePath, InstalledAppInfo& out);

bool setLaunchAtLogin(bool enable);
bool isLaunchAtLoginEnabled();

// Windows has no permission prompts for keyboard access. These report whether Inline is actually able to work.
void setKeyboardHookHealthy(bool healthy);
bool checkInputMonitoringPermission();          // the keyboard hook is installed
bool checkAccessibilityPermission(bool prompt); // UI Automation is reachable
inline void openInputMonitoringSettings() {}
inline void openAccessibilitySettings() {}

std::string getSelectedTextFromFrontmostApp();
bool waitForModifiersReleased(int timeoutMs);

struct PowerState { bool onBattery = false; bool saver = false; };
PowerState currentPowerState();

inline bool startedAtLogin() { return false; } // Windows passes --background instead
bool systemAutocorrectIsOn();     // "Autocorrect misspelled words" for hardware keyboards; off unless enabled
void openSystemAutocorrectSettings();

// Uninstalling hands over to the uninstaller that Setup placed beside Inline.exe.
bool canUninstall(std::string& whyNot);
bool uninstallApplication(bool deleteData, std::string& problem);
void restartApplication(); // starts a fresh copy that waits for this one to quit
