#import <Cocoa/Cocoa.h>
#import <gtest/gtest.h>
#include "platform/mac/inject/mac_injector.h"
#include "core/injection/token_validation.h"
#include "platform/mac/hook/synthetic_filter.h"
#include <Carbon/Carbon.h>

TEST(InjectorIntegration, PacingAndOpExecution) {
    MacInjector injector;
    injector.setValidToken(InjectionOp::TIER1, 10);
    EXPECT_TRUE(shouldApplyOp(InjectionOp{InjectionOp::TYPE_TEXT, 0, L"test", 10, InjectionOp::TIER1}, 10));
    EXPECT_FALSE(shouldApplyOp(InjectionOp{InjectionOp::TYPE_TEXT, 0, L"test", 10, InjectionOp::TIER1}, 11));
}

namespace {
// One line per event: "<" is a deletion, "+text" a typed chunk, "^<" and "^+" their releases, "r" marks a repeat.
std::vector<std::string> eventsFor(int backspaces, const std::wstring& text, bool releaseLast = false) {
    std::vector<std::string> out;
    MacInjector injector;
    injector.setReleaseLastForTest(releaseLast);
    injector.setEventSinkForTest([&](CGEventRef e) {
        EXPECT_EQ(CGEventGetIntegerValueField(e, kCGEventSourceUserData), kOurAppMagicTagValue);
        EXPECT_EQ(CGEventGetFlags(e) & (kCGEventFlagMaskCommand | kCGEventFlagMaskAlternate | kCGEventFlagMaskShift), 0u);
        const bool up = CGEventGetType(e) == kCGEventKeyUp;
        if (CGEventGetIntegerValueField(e, kCGKeyboardEventKeycode) == kVK_Delete) {
            out.push_back(up ? "^<" : CGEventGetIntegerValueField(e, kCGKeyboardEventAutorepeat) ? "<r" : "<");
            return;
        }
        UniChar units[64];
        UniCharCount n = 0;
        CGEventKeyboardGetUnicodeString(e, 64, &n, units);
        out.push_back(up ? "^+" : std::string("+") + [[NSString stringWithCharacters:units length:n] UTF8String]);
    });
    InjectionOp op;
    op.type = InjectionOp::REPLACE_TEXT;
    op.count = backspaces;
    op.text = text;
    EXPECT_TRUE(injector.executeImmediate(op));
    return out;
}
using Events = std::vector<std::string>;
}

TEST(InjectorIntegration, KeysArePairedInOrdinaryApps) {
    EXPECT_EQ(eventsFor(2, L"he "), (Events{"<", "^<", "<", "^<", "+he ", "^+"}));
    EXPECT_EQ(eventsFor(3, L""), (Events{"<", "^<", "<", "^<", "<", "^<"}));
    EXPECT_EQ(eventsFor(0, L"abc"), (Events{"+abc", "^+"}));
}
TEST(InjectorIntegration, InBrowsersTheWordIsCompleteBeforeAnyKeyIsReleased) {
    EXPECT_EQ(eventsFor(2, L"he ", true), (Events{"<", "<", "+he ", "^<", "^+"})); // and none is marked as a repeat
    EXPECT_EQ(eventsFor(3, L"", true), (Events{"<", "<", "<", "^<"}));
}
TEST(InjectorIntegration, DirectReplacementNeedsTheExactTextBeforeTheCaret) {
    EXPECT_TRUE(endsWithExpected(L"I saw teh", L"teh"));
    EXPECT_TRUE(endsWithExpected(L"I don\u2019t", L"don't")); // the app curled the quote
    EXPECT_FALSE(endsWithExpected(L"I saw te", L"teh"));       // the last key has not arrived yet
    EXPECT_FALSE(endsWithExpected(L"eh", L"teh"));
    EXPECT_FALSE(endsWithExpected(L"anything", L""));
}
TEST(InjectorIntegration, LongTextKeepsEveryCharacterEvenAnEmojiOnTheSeam) {
    for (int lead = 12; lead <= 18; ++lead) {
        const std::wstring text = std::wstring(static_cast<size_t>(lead), L'a') + L"\U0001F600" + std::wstring(20, L'b');
        std::string typed;
        for (const std::string& e : eventsFor(0, text)) if (e[0] == '+') typed += e.substr(1);
        EXPECT_EQ(typed, std::string(static_cast<size_t>(lead), 'a') + "\xF0\x9F\x98\x80" + std::string(20, 'b')) << lead;
    }
}
