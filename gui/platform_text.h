#pragma once

#include "core/config/keycode.h"
#include <QString>
#include <QStringList>
#include <algorithm>

// Wording and shortcuts that differ between macOS and Windows. Everything else in the UI is shared.
namespace ptext {

struct Shortcut { KeyCode key; ModifierFlags mods; };
constexpr int kShortcutCount = 6;

inline Shortcut addWordShortcut(int index) {
    switch (std::clamp(index, 0, kShortcutCount - 1)) {
        case 1: return {KeyCode::I, Mod::Cmd | Mod::Option | Mod::Shift};
        case 2: return {KeyCode::D, Mod::Cmd | Mod::Shift};
        case 3: return {KeyCode::D, Mod::Option | Mod::Shift};
        case 4: return {KeyCode::D, Mod::Control | Mod::Option};
#ifdef _WIN32
        case 5: return {KeyCode::I, Mod::Control | Mod::Option}; // Cmd+Opt+D would collide with choice 4
#else
        case 5: return {KeyCode::D, Mod::Cmd | Mod::Option};
#endif
        default: return {KeyCode::D, Mod::Cmd | Mod::Option | Mod::Shift};
    }
}

// Key caps in display order.
inline QStringList keycaps(Shortcut s) {
    QStringList out;
#ifdef _WIN32
    if (s.mods & (Mod::Cmd | Mod::Control)) out << "Ctrl";
    if (s.mods & Mod::Option) out << "Alt";
    if (s.mods & Mod::Shift) out << "Shift";
#else
    if (s.mods & Mod::Control) out << QString::fromUtf8("\u2303");
    if (s.mods & Mod::Cmd) out << QString::fromUtf8("\u2318");
    if (s.mods & Mod::Option) out << QString::fromUtf8("\u2325");
    if (s.mods & Mod::Shift) out << QString::fromUtf8("\u21E7");
#endif
    out << QString(QChar('A' + static_cast<int>(s.key) - static_cast<int>(KeyCode::A)));
    return out;
}

inline QString shortLabel(Shortcut s) {
#ifdef _WIN32
    return keycaps(s).join("+");
#else
    return keycaps(s).join("");
#endif
}

inline QString longLabel(Shortcut s) {
#ifdef _WIN32
    return keycaps(s).join(" + ");
#else
    QStringList names;
    if (s.mods & Mod::Control) names << "Control";
    if (s.mods & Mod::Cmd) names << "Cmd";
    if (s.mods & Mod::Option) names << "Option";
    if (s.mods & Mod::Shift) names << "Shift";
    names << keycaps(s).last();
    return QString("%1  (%2)").arg(shortLabel(s), names.join(" + "));
#endif
}

#ifdef _WIN32
inline constexpr bool kHasPermissionPrompts = false;
inline constexpr const char* kPlatform = "Windows";
inline constexpr const char* kDevice = "PC";
inline constexpr const char* kTray = "system tray";
inline constexpr const char* kAppIds = "app names";
inline constexpr const char* kAppIdsTitle = "Apps";
inline constexpr const char* kAppIdExamples = "windowsterminal.exe\ncode.exe\nmstsc.exe";
inline constexpr const char* kGhostAppIdExamples = "windowsterminal.exe\npowershell.exe\nwezterm-gui.exe";
inline constexpr const char* kHookDescription = "Native Windows keyboard hook state.";
inline constexpr const char* kTextAccessTitle = "Text Access";
inline constexpr const char* kTextAccessDetail = "Lets Inline recognise password boxes and see the word at your cursor.";
inline constexpr const char* kKeyAccessTitle = "Keyboard Engine";
inline constexpr const char* kKeyAccessDetail = "Notices typos the moment you press space, in any app.";
inline constexpr const char* kPermissionsHeading = "System status";
inline constexpr const char* kPermissionsIntro = "Windows needs no special permissions. This is a live health check.";
inline constexpr const char* kPermissionsOk = "Inline is active and ready to use.";
inline constexpr const char* kPermissionsMissing = "Something is blocking its keyboard engine. Quit Inline and open it again. If that does not help, restart your PC.";
inline constexpr const char* kPermissionGood = "Working";
inline constexpr const char* kPermissionBad = "Unavailable";
inline constexpr const char* kPermissionsSection = "SYSTEM STATUS";
#else
inline constexpr bool kHasPermissionPrompts = true;
inline constexpr const char* kPlatform = "macOS";
inline constexpr const char* kDevice = "Mac";
inline constexpr const char* kTray = "menu bar";
inline constexpr const char* kAppIds = "bundle identifiers";
inline constexpr const char* kAppIdsTitle = "Bundle IDs";
inline constexpr const char* kAppIdExamples = "com.apple.Terminal\ncom.googlecode.iterm2\ncom.microsoft.VSCode";
inline constexpr const char* kGhostAppIdExamples = "com.apple.Terminal\ncom.googlecode.iterm2\ndev.warp.Warp-Stable\ncom.mitchellh.ghostty";
inline constexpr const char* kHookDescription = "Native macOS CGEventTap pipeline state.";
inline constexpr const char* kTextAccessTitle = "Accessibility";
inline constexpr const char* kTextAccessDetail = "Required to insert corrected words and capture selected text.";
inline constexpr const char* kKeyAccessTitle = "Input Monitoring";
inline constexpr const char* kKeyAccessDetail = "Required to detect typos when you press space in any app.";
inline constexpr const char* kPermissionsHeading = "System permissions";
inline constexpr const char* kPermissionsIntro = "Grant required macOS permissions to enable autocorrection.";
inline constexpr const char* kPermissionsOk = "All permissions granted. Inline is active and ready to use.";
inline constexpr const char* kPermissionsMissing = "Grant both permissions above to enable real-time autocorrection.";
inline constexpr const char* kPermissionGood = "Granted";
inline constexpr const char* kPermissionBad = "Required";
inline constexpr const char* kPermissionsSection = "SYSTEM PERMISSIONS";
#endif

} // namespace ptext
