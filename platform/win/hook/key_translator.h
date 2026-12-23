#pragma once

#include "core/engine/key_event.h"
#include "platform/win/win_common.h"

struct ModifierState {
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool win = false;
    bool caps = false;
};

KeyCode keyCodeFromVk(UINT vk);
UINT vkFromKeyCode(KeyCode key);
bool isModifierVk(UINT vk);

// Chinese, Japanese and Korean input methods compose text we cannot see from key events alone.
bool layoutUsesIme(HKL layout);

// Turns a hardware key into the text it produces under the active layout (AZERTY, Dvorak, AltGr, ...).
KeyEvent translateKey(UINT vk, UINT scanCode, const ModifierState& mods, HKL layout);
