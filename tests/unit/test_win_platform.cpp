#include <gtest/gtest.h>
#include <map>
#include "platform/win/focus/foreground_app.h"
#include "platform/win/hook/key_translator.h"
#include "platform/win/inject/win_injector.h"
#include "platform/win/monitor/win_input_monitor.h"

namespace {
const TriggerKey kSpace{VK_SPACE, 0x39, false};
InjectionOp replaceOp(int count, const std::wstring& text, bool trigger) {
    InjectionOp op;
    op.type = InjectionOp::REPLACE_TEXT;
    op.count = count;
    op.text = text;
    op.endsWithTriggerKey = trigger;
    return op;
}
HKL layout(const wchar_t* id) { return LoadKeyboardLayoutW(id, KLF_NOTELLSHELL); }
KeyEvent translate(UINT vk, ModifierState m, HKL l) { return translateKey(vk, MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, l), m, l); }
}

TEST(InputBatch, EveryEventCarriesOurTag) {
    for (const INPUT& in : buildInputBatch(replaceOp(3, L"abc ", true), {true, true}, kSpace)) {
        EXPECT_EQ(in.ki.dwExtraInfo, kInlineInputTag);
    }
}
namespace {
bool isUp(const INPUT& in) { return (in.ki.dwFlags & KEYEVENTF_KEYUP) != 0; }
}
TEST(InputBatch, LettersAreReleasedOnlyAfterTheWordIsComplete) {
    const auto b = buildInputBatch(replaceOp(2, L"he ", true), {}, kSpace);
    ASSERT_EQ(b.size(), 2u * 2 + 2u + 1u + 2u); // deletions, letters, the real key, then the releases
    EXPECT_EQ(b[4].ki.wScan, L'h');
    EXPECT_EQ(b[5].ki.wScan, L'e');
    EXPECT_EQ(b[6].ki.wVk, VK_SPACE);
    for (size_t i = 4; i < b.size(); ++i) EXPECT_EQ(isUp(b[i]), i >= 7) << i;
}
TEST(InputBatch, NoKeyIsEverPressedTwiceWithoutARelease) { // Windows would merge the two into one
    for (const wchar_t* text : {L"eel ", L"address ", L"aaa ", L"a "}) {
        std::map<std::pair<WORD, WORD>, bool> held;
        const auto batch = buildInputBatch(replaceOp(4, text, true), {}, kSpace);
        for (const INPUT& in : batch) {
            bool& down = held[{in.ki.wVk, in.ki.wScan}];
            EXPECT_EQ(down, isUp(in));
            down = !isUp(in);
        }
        for (const auto& [key, down] : held) EXPECT_EQ(down, key.first == VK_SPACE) << key.first << "/" << key.second;
    }
}
TEST(InputBatch, OnlyTheRealKeyIsLeftDown) {
    // The user is still holding it, and their own release completes it.
    int down = 0;
    for (const INPUT& in : buildInputBatch(replaceOp(3, L"eel ", true), {}, kSpace)) {
        if (in.ki.wVk == VK_SPACE) EXPECT_FALSE(isUp(in));
        if (in.ki.wVk == VK_BACK) down = isUp(in) ? 0 : down + 1;
        if (in.ki.dwFlags & KEYEVENTF_UNICODE) EXPECT_NE(in.ki.wScan, L' ');
    }
    EXPECT_EQ(down, 0) << "Backspace left stuck down";
}
TEST(InputBatch, ShiftIsReleasedForTheEditAndRestoredBeforeTheKey) {
    const auto b = buildInputBatch(replaceOp(1, L"x?", true), {true, false}, {VK_OEM_2, 0x35, false});
    ASSERT_EQ(b.size(), 7u); // Shift up, Backspace, x, Shift down, the real key, release x
    EXPECT_EQ(b[0].ki.wVk, VK_LSHIFT);
    EXPECT_TRUE(isUp(b[0]));
    EXPECT_EQ(b[4].ki.wVk, VK_LSHIFT);
    EXPECT_FALSE(isUp(b[4]));
    EXPECT_EQ(b[5].ki.wVk, VK_OEM_2);
}
TEST(InputBatch, UndoTypesPlainText) {
    const auto b = buildInputBatch(replaceOp(3, L"eh", false), {}, kSpace);
    EXPECT_EQ(b.size(), 3u * 2 + 2u * 2);
    EXPECT_TRUE(b.back().ki.dwFlags & KEYEVENTF_UNICODE);
}

TEST(TextSwap, OnlyWindowsOwnTextBoxes) {
    for (const wchar_t* c : {L"Edit", L"EDIT", L"RICHEDIT50W", L"RichEditD2DPT", L"RichEdit20W"}) EXPECT_TRUE(isNativeTextBoxClass(c));
    for (const wchar_t* c : {L"Chrome_RenderWidgetHostHWND", L"_WwG", L"Scintilla", L"ConsoleWindowClass", L"RichEdit", L""}) {
        EXPECT_FALSE(isNativeTextBoxClass(c));
    }
}

TEST(KeyTranslation, UsQwerty) {
    const HKL us = layout(L"00000409");
    EXPECT_EQ(translate('A', {}, us).ch, L'a');
    ModifierState shift; shift.shift = true;
    EXPECT_EQ(translate('A', shift, us).ch, L'A');
    EXPECT_EQ(translate(VK_OEM_2, shift, us).ch, L'?');
    ModifierState caps; caps.caps = true;
    EXPECT_EQ(translate('A', caps, us).ch, L'A');
    EXPECT_EQ(translate('1', caps, us).ch, L'1');
    EXPECT_EQ(translate(VK_NUMPAD7, {}, us).ch, L'7');
}
TEST(KeyTranslation, ShortcutsAreNotText) {
    const HKL us = layout(L"00000409");
    ModifierState ctrl; ctrl.ctrl = true;
    EXPECT_TRUE(translate('V', ctrl, us).isShortcut);
    EXPECT_TRUE(translate(VK_BACK, ctrl, us).isShortcut);
    ModifierState alt; alt.alt = true;
    EXPECT_TRUE(translate('F', alt, us).isShortcut);
    ModifierState both; both.ctrl = both.alt = true;
    EXPECT_TRUE(translate('D', both, us).isShortcut);
}
TEST(KeyTranslation, FrenchAzertyAndGermanAltGr) {
    const HKL fr = layout(L"0000040C");
    if (LOWORD(reinterpret_cast<ULONG_PTR>(fr)) == 0x040C) {
        EXPECT_EQ(translate('2', {}, fr).ch, L'\u00E9');
        EXPECT_TRUE(translate(VK_OEM_6, {}, fr).isUntracked); // circumflex dead key
    }
    const HKL de = layout(L"00000407");
    if (LOWORD(reinterpret_cast<ULONG_PTR>(de)) == 0x0407) {
        ModifierState altgr; altgr.ctrl = altgr.alt = true;
        const KeyEvent at = translate('Q', altgr, de);
        EXPECT_EQ(at.ch, L'@');
        EXPECT_FALSE(at.isShortcut);
    }
}
TEST(KeyTranslation, InputMethodsAreRecognised) {
    EXPECT_TRUE(layoutUsesIme(reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04110411))));
    EXPECT_FALSE(layoutUsesIme(reinterpret_cast<HKL>(static_cast<ULONG_PTR>(0x04090409))));
}
TEST(KeyTranslation, KeyCodesRoundTrip) {
    for (KeyCode k : {KeyCode::D, KeyCode::K, KeyCode::Num5, KeyCode::F4, KeyCode::Tab, KeyCode::Home}) {
        EXPECT_EQ(keyCodeFromVk(vkFromKeyCode(k)), k);
    }
}

TEST(AppMatching, IsExactAndCaseInsensitive) {
    const AppIdentity word{1, "winword.exe", "c:\\office\\winword.exe"};
    EXPECT_TRUE(appMatches(word, {"WINWORD.EXE"}));
    EXPECT_TRUE(appMatches(word, {"winword"}));
    EXPECT_TRUE(appMatches(word, {"C:/Office/WinWord.exe"}));
    EXPECT_FALSE(appMatches(word, {"word"}));
    EXPECT_FALSE(appMatches({1, "1password.exe", ""}, {"word", "password"}));
    EXPECT_FALSE(appMatches({}, {"anything", ""}));
}
TEST(Watchdog, OnlyFiresWhenKeysArriveButTheHookIsSilent) {
    EXPECT_TRUE(hookLooksDead(10, 0));
    EXPECT_FALSE(hookLooksDead(10, 9));
    EXPECT_FALSE(hookLooksDead(0, 0));
    EXPECT_FALSE(hookLooksDead(2, 0));
}
