#pragma once

#include <string>
#include <vector>
#include <mutex>
#include "core/config/keycode.h"

// Apps are named by bundle identifier on macOS and by executable on Windows.
inline std::vector<std::string> defaultGhostDisabledApps() {
#ifdef _WIN32
    return {"windowsterminal.exe", "cmd.exe", "powershell.exe", "pwsh.exe", "conhost.exe", "wezterm-gui.exe",
            "alacritty.exe", "mintty.exe", "putty.exe"};
#else
    return {
        "com.apple.Terminal",
        "com.googlecode.iterm2",
        "dev.warp.Warp-Stable",
        "com.mitchellh.ghostty"
    };
#endif
}

inline std::vector<std::string> defaultDisabledApps() {
#ifdef _WIN32
    // These forward raw keys to another machine, which would receive the correction as garbage or twice.
    std::vector<std::string> apps = defaultGhostDisabledApps(); // shell commands are not prose
    for (const char* a : {"mstsc.exe", "msrdc.exe", "vmconnect.exe", "vmware.exe", "vmware-view.exe", "virtualboxvm.exe"}) apps.push_back(a);
    return apps;
#else
    // Shell commands are not prose: "git stauts" should fail loudly, not turn into "git status" or something else.
    return defaultGhostDisabledApps();
#endif
}

// Typing `from` and then a space or punctuation inserts `to`.
struct TextReplacement {
    std::string from;
    std::string to;
    bool operator==(const TextReplacement& o) const { return from == o.from && to == o.to; }
};

struct AppConfig {
    bool masterEnabled = true;
    bool launchAtLogin = true;
    bool singleKeyUndoEnabled = true;
    bool splitRunTogetherWords = true;
    int  appTheme = 1; // 0 = System, 1 = Light (default), 2 = Dark
    KeyCode toggleHotkey = KeyCode::None;
    int  addWordHotkeyIndex = 0; // 0 = Cmd+Opt+Shift+D, 1 = Cmd+Opt+Shift+I, 2 = Cmd+Shift+D, 3 = Opt+Shift+D, 4 = Ctrl+Opt+D, 5 = Cmd+Opt+D
    float correctionAggressiveness = 0.5f;
    int   maxDictionaryEditDistance = 2;
    std::vector<std::string> ignoreWords;
    std::vector<TextReplacement> replacements;
    bool  learnFromUndo = true; // undoing the same correction twice saves the word as a known word
    bool  sentenceCorrectionEnabled = true;
    float sentenceCorrectionIntensity = 0.5f;
    bool  ghostTextEnabled = false; // Off by default (Beta feature under testing; experimental on Macs)
    KeyCode acceptKey = KeyCode::Tab;
    enum class PredictionLength {
        Conservative = 0,
        Balanced = 1,
        Verbose = 2,
        SingleWord = 3
    } predictionLength = PredictionLength::Balanced;
    bool  smartPredictionsEnabled = true;
    int   ghostAcceptMode = 0; // 0 = Whole suggestion, 1 = One word
    int   ghostStyle = 1;      // 0 = Subtle, 1 = Standard, 2 = High contrast
    std::vector<std::string> disabledApps = defaultDisabledApps();
    std::vector<std::string> ghostDisabledApps = defaultGhostDisabledApps();
    int   onboardingVersion = 3;
};

extern std::mutex configMutex;
extern AppConfig sharedConfig;
