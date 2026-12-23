#include "platform/win/hook/key_translator.h"

KeyCode keyCodeFromVk(UINT vk) {
    if (vk >= 'A' && vk <= 'Z') return static_cast<KeyCode>(static_cast<uint32_t>(KeyCode::A) + (vk - 'A'));
    if (vk >= '0' && vk <= '9') return static_cast<KeyCode>(static_cast<uint32_t>(KeyCode::Num0) + (vk - '0'));
    if (vk >= VK_F1 && vk <= VK_F12) return static_cast<KeyCode>(static_cast<uint32_t>(KeyCode::F1) + (vk - VK_F1));
    switch (vk) {
        case VK_RETURN: return KeyCode::Return;
        case VK_TAB:    return KeyCode::Tab;
        case VK_SPACE:  return KeyCode::Space;
        case VK_BACK:   return KeyCode::Backspace;
        case VK_ESCAPE: return KeyCode::Escape;
        case VK_LEFT:   return KeyCode::LeftArrow;
        case VK_RIGHT:  return KeyCode::RightArrow;
        case VK_UP:     return KeyCode::UpArrow;
        case VK_DOWN:   return KeyCode::DownArrow;
        case VK_HOME:   return KeyCode::Home;
        case VK_END:    return KeyCode::End;
        case VK_PRIOR:  return KeyCode::PageUp;
        case VK_NEXT:   return KeyCode::PageDown;
        default:        return KeyCode::Unknown;
    }
}

UINT vkFromKeyCode(KeyCode key) {
    for (UINT vk = 1; vk < 255; ++vk) {
        if (keyCodeFromVk(vk) == key) return vk;
    }
    return 0;
}

bool isModifierVk(UINT vk) {
    switch (vk) {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
            return true;
        default:
            return false;
    }
}

bool layoutUsesIme(HKL layout) {
    const LANGID lang = LOWORD(reinterpret_cast<ULONG_PTR>(layout));
    const WORD primary = PRIMARYLANGID(lang);
    return primary == LANG_CHINESE || primary == LANG_JAPANESE || primary == LANG_KOREAN;
}

KeyEvent translateKey(UINT vk, UINT scanCode, const ModifierState& mods, HKL layout) {
    KeyEvent ev;
    ev.key = keyCodeFromVk(vk);
    ev.mods = (mods.shift ? Mod::Shift : 0u) | (mods.ctrl ? Mod::Control : 0u) | (mods.alt ? Mod::Option : 0u) |
              (mods.win ? Mod::Cmd : 0u);

    if (vk == VK_PACKET || vk == VK_PROCESSKEY) { // text typed by another tool, or owned by an input method
        ev.isUntracked = true;
        return ev;
    }

    BYTE state[256] = {};
    if (mods.shift) state[VK_SHIFT] = 0x80;
    if (mods.caps) state[VK_CAPITAL] = 0x01;
    const bool maybeAltGr = mods.ctrl && mods.alt && !mods.win;
    if (maybeAltGr) state[VK_CONTROL] = state[VK_MENU] = 0x80;

    wchar_t buf[8] = {};
    constexpr UINT kDoNotTouchKeyboardState = 0x4; // otherwise we would eat the user's pending dead key
    const int n = ToUnicodeEx(vk, scanCode, state, buf, 8, kDoNotTouchKeyboardState, layout);
    const bool printable = n == 1 && buf[0] >= L' ' && buf[0] != 0x7F;

    // AltGr arrives as Ctrl+Alt. It is text only if the layout says it produces some.
    if (mods.win || ((mods.ctrl || mods.alt) && !(maybeAltGr && printable))) {
        ev.isShortcut = true;
        return ev;
    }
    if (n < 0 || n > 1) { // dead key, or one key producing several characters
        ev.isUntracked = true;
        return ev;
    }
    if (printable) {
        if (layoutUsesIme(layout)) {
            ev.isUntracked = true;
            return ev;
        }
        ev.ch = buf[0];
    }
    return ev;
}
