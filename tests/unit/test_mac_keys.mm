#include <gtest/gtest.h>
#include "platform/mac/hook/key_translator.h"
#import <Carbon/Carbon.h>

static KeyEvent press(int code, uint64_t flags = 0) {
    RawKeyEvent raw;
    raw.keyCode = code;
    raw.flags = flags;
    return translateMacKey(raw);
}
static const uint64_t kShift = kCGEventFlagMaskShift, kOption = kCGEventFlagMaskAlternate, kCaps = kCGEventFlagMaskAlphaShift;

TEST(MacKeys, UsLayout) {
    ASSERT_TRUE(useKeyboardLayoutForTest("com.apple.keylayout.US"));
    EXPECT_EQ(press(kVK_ANSI_A).ch, L'a');
    EXPECT_EQ(press(kVK_ANSI_A, kShift).ch, L'A');
    EXPECT_EQ(press(kVK_ANSI_A, kCaps).ch, L'A');
    EXPECT_EQ(press(kVK_ANSI_1, kCaps).ch, L'1');
    EXPECT_EQ(press(kVK_ANSI_Slash, kShift).ch, L'?');
    EXPECT_EQ(press(kVK_Space).ch, L' ');
    EXPECT_EQ(press(kVK_ANSI_Keypad7).ch, L'7') << "number pad digits are digits";
    EXPECT_EQ(press(kVK_F5).ch, L'\0');
    EXPECT_FALSE(press(kVK_F5).isUntracked);
}
TEST(MacKeys, OptionCharactersAndAccents) {
    ASSERT_TRUE(useKeyboardLayoutForTest("com.apple.keylayout.US"));
    EXPECT_TRUE(press(kVK_ANSI_E, kOption).isUntracked) << "waits for the letter to accent";
    EXPECT_EQ(press(kVK_ANSI_Semicolon, kOption).ch, L'\u2026');
}
TEST(MacKeys, FrenchGermanAndDvorak) {
    ASSERT_TRUE(useKeyboardLayoutForTest("com.apple.keylayout.French"));
    EXPECT_EQ(press(kVK_ANSI_Q).ch, L'a');
    EXPECT_EQ(press(kVK_ANSI_2).ch, L'\u00E9');
    EXPECT_EQ(press(kVK_ANSI_2, kShift).ch, L'2');
    ASSERT_TRUE(useKeyboardLayoutForTest("com.apple.keylayout.German"));
    EXPECT_EQ(press(kVK_ANSI_Y).ch, L'z');
    ASSERT_TRUE(useKeyboardLayoutForTest("com.apple.keylayout.Dvorak"));
    EXPECT_EQ(press(kVK_ANSI_S).ch, L'o');
}
TEST(MacKeys, ShortcutsAreNotText) {
    ASSERT_TRUE(useKeyboardLayoutForTest("com.apple.keylayout.US"));
    EXPECT_TRUE(press(kVK_ANSI_V, kCGEventFlagMaskCommand).isShortcut);
    EXPECT_TRUE(press(kVK_Delete, kOption).isShortcut);
    EXPECT_FALSE(press(kVK_Delete).isShortcut);
    EXPECT_EQ(press(kVK_Delete).key, KeyCode::Backspace);
}
TEST(MacKeys, TextFromOtherToolsIsNotTheLetterA) {
    ASSERT_TRUE(useKeyboardLayoutForTest("com.apple.keylayout.US"));
    RawKeyEvent raw;
    raw.keyCode = 0;
    raw.payload = 0xFFFF;
    EXPECT_TRUE(translateMacKey(raw).isUntracked);
    raw.payload = 'a';
    EXPECT_EQ(translateMacKey(raw).ch, L'a');
}
