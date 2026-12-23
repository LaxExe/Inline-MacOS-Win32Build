#include "platform/mac/hook/key_translator.h"
#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>
#include <memory>
#include <mutex>
#include <vector>

namespace {

struct Layout {
    std::vector<uint8_t> data;   // a UCKeyboardLayout
    bool composesText = false;   // Pinyin, Kana, Hangul...: what appears is not what was typed
};

std::mutex gLayoutMutex;
std::shared_ptr<const Layout> gLayout;

std::shared_ptr<const Layout> currentLayout() {
    std::lock_guard<std::mutex> lock(gLayoutMutex);
    return gLayout;
}

bool adopt(TISInputSourceRef layoutSource, TISInputSourceRef inputSource) {
    auto next = std::make_shared<Layout>();
    if (layoutSource) {
        const auto data = static_cast<CFDataRef>(TISGetInputSourceProperty(layoutSource, kTISPropertyUnicodeKeyLayoutData));
        if (data) next->data.assign(CFDataGetBytePtr(data), CFDataGetBytePtr(data) + CFDataGetLength(data));
    }
    if (inputSource) {
        const auto type = static_cast<CFStringRef>(TISGetInputSourceProperty(inputSource, kTISPropertyInputSourceType));
        next->composesText = type && !CFEqual(type, kTISTypeKeyboardLayout);
    }
    const bool ok = !next->data.empty();
    std::lock_guard<std::mutex> lock(gLayoutMutex);
    gLayout = std::move(next);
    return ok;
}

void refresh() {
    TISInputSourceRef layout = TISCopyCurrentKeyboardLayoutInputSource();
    TISInputSourceRef input = TISCopyCurrentKeyboardInputSource();
    adopt(layout, input);
    if (layout) CFRelease(layout);
    if (input) CFRelease(input);
}

KeyCode namedKey(int64_t code) {
    switch (code) {
        case kVK_LeftArrow: return KeyCode::LeftArrow;
        case kVK_RightArrow: return KeyCode::RightArrow;
        case kVK_UpArrow: return KeyCode::UpArrow;
        case kVK_DownArrow: return KeyCode::DownArrow;
        case kVK_Escape: return KeyCode::Escape;
        case kVK_Home: return KeyCode::Home;
        case kVK_End: return KeyCode::End;
        case kVK_PageUp: return KeyCode::PageUp;
        case kVK_PageDown: return KeyCode::PageDown;
        case kVK_Delete: return KeyCode::Backspace;
        case kVK_Return: case kVK_ANSI_KeypadEnter: return KeyCode::Return;
        case kVK_Tab: return KeyCode::Tab;
        case kVK_Space: return KeyCode::Space;
        default: return KeyCode::Unknown;
    }
}

} // namespace

void startKeyboardLayoutTracking() {
    refresh();
    static bool observing = false;
    if (observing) return;
    observing = true;
    [[NSDistributedNotificationCenter defaultCenter]
        addObserverForName:(__bridge NSString*)kTISNotifySelectedKeyboardInputSourceChanged
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification*) { refresh(); }];
}

bool useKeyboardLayoutForTest(const std::string& sourceId) {
    @autoreleasepool {
        NSDictionary* filter = @{(__bridge NSString*)kTISPropertyInputSourceID: @(sourceId.c_str())};
        NSArray* found = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)filter, true));
        if (found.count == 0) return false;
        const auto source = (__bridge TISInputSourceRef)found[0];
        return adopt(source, source);
    }
}

KeyEvent translateMacKey(const RawKeyEvent& raw) {
    KeyEvent ev;
    const bool shift = (raw.flags & kCGEventFlagMaskShift) != 0;
    const bool option = (raw.flags & kCGEventFlagMaskAlternate) != 0;
    const bool caps = (raw.flags & kCGEventFlagMaskAlphaShift) != 0;
    ev.key = namedKey(raw.keyCode);
    ev.mods = (shift ? Mod::Shift : 0u) | (option ? Mod::Option : 0u) |
              ((raw.flags & kCGEventFlagMaskControl) ? Mod::Control : 0u) |
              ((raw.flags & kCGEventFlagMaskCommand) ? Mod::Cmd : 0u);
    ev.isAutorepeat = raw.isAutorepeat;
    ev.isShortcut = (ev.mods & (Mod::Cmd | Mod::Control)) != 0 ||
                    (option && ev.key == KeyCode::Backspace); // deletes a whole word
    if (ev.isShortcut || (ev.key != KeyCode::Unknown && ev.key != KeyCode::Space)) return ev;

    const auto layout = currentLayout();
    if (!layout || layout->data.empty() || layout->composesText) {
        ev.isUntracked = true;
        return ev;
    }
    const UInt32 modifiers = ((shift ? shiftKey : 0) | (option ? optionKey : 0) | (caps ? alphaLock : 0)) >> 8;
    UInt32 deadKeyState = 0;
    UniChar text[8] = {};
    UniCharCount length = 0;
    const OSStatus status = UCKeyTranslate(reinterpret_cast<const UCKeyboardLayout*>(layout->data.data()),
                                           static_cast<UInt16>(raw.keyCode), kUCKeyActionDown, modifiers, LMGetKbdType(), 0,
                                           &deadKeyState, 8, &length, text);
    if (status != noErr || length > 1 || deadKeyState != 0) { // an accent waiting for its letter
        ev.isUntracked = true;
        return ev;
    }
    if (length == 1 && text[0] >= L' ' && text[0] != 0x7F && !(text[0] >= 0xF700 && text[0] <= 0xF8FF)) {
        ev.ch = static_cast<wchar_t>(text[0]);
    }
    // Text expanders and dictation send whole strings under key code 0, which is also the letter A.
    if (raw.keyCode == 0 && raw.payload != 0 && raw.payload != static_cast<uint16_t>(ev.ch)) {
        ev.isUntracked = true;
        ev.ch = L'\0';
    }
    return ev;
}
