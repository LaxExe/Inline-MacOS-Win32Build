#pragma once

#include "core/config/keycode.h"

// One key press, already translated by the platform layer. Nothing in here is OS specific.
struct KeyEvent {
    KeyCode key = KeyCode::Unknown;
    wchar_t ch = L'\0';          // text the key produces, or 0
    ModifierFlags mods = 0;      // Mod::*
    bool isAutorepeat = false;
    bool isShortcut = false;     // command chord: the app will act on it instead of inserting text
    bool isUntracked = false;    // text will change in a way we cannot predict (IME, dead key)
};
