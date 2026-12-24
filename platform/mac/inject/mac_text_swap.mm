#include "platform/mac/inject/mac_text_swap.h"
#import <Cocoa/Cocoa.h>
#include <algorithm>
#include <unistd.h>
#include <vector>

namespace {

constexpr float kTimeoutSeconds = 0.03f;     // a healthy app answers in well under a millisecond
constexpr float kRecoverSeconds = 0.3f;      // once an edit has begun, finding out how it ended is worth a wait
// The app may still be handling the key before this one.
constexpr CFTimeInterval kLastKeyWait = 0.025;
constexpr useconds_t kLastKeyPauseUs = 1000;
constexpr CFTimeInterval kAvoidSlowApp = 3.0; // an app busy enough to keep us waiting gets key events for a while

template <typename T>
class Held {
public:
    explicit Held(T ref = nullptr) : ref_(ref) {}
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;
    ~Held() { if (ref_) CFRelease(ref_); }
    T get() const { return ref_; }
    T* out() { return &ref_; }
    explicit operator bool() const { return ref_ != nullptr; }
private:
    T ref_;
};

bool caretRange(AXUIElementRef el, CFRange& out, AXError* error = nullptr) {
    Held<CFTypeRef> v;
    const AXError e = AXUIElementCopyAttributeValue(el, kAXSelectedTextRangeAttribute, v.out());
    if (error) *error = e;
    return e == kAXErrorSuccess && v && CFGetTypeID(v.get()) == AXValueGetTypeID() &&
           AXValueGetValue(static_cast<AXValueRef>(v.get()), kAXValueTypeCFRange, &out);
}

std::wstring textIn(AXUIElementRef el, CFRange range) {
    Held<AXValueRef> param(AXValueCreate(kAXValueTypeCFRange, &range));
    Held<CFTypeRef> v;
    if (AXUIElementCopyParameterizedAttributeValue(el, kAXStringForRangeParameterizedAttribute, param.get(), v.out()) != kAXErrorSuccess ||
        !v || CFGetTypeID(v.get()) != CFStringGetTypeID()) return {};
    const auto s = static_cast<CFStringRef>(v.get());
    std::vector<UniChar> units(static_cast<size_t>(CFStringGetLength(s)));
    CFStringGetCharacters(s, CFRangeMake(0, CFStringGetLength(s)), units.data());
    return {units.begin(), units.end()};
}

bool settable(AXUIElementRef el, CFStringRef name) {
    Boolean yes = false;
    return AXUIElementIsAttributeSettable(el, name, &yes) == kAXErrorSuccess && yes;
}

NSString* stringAttribute(AXUIElementRef el, CFStringRef name) {
    CFTypeRef v = nullptr;
    if (AXUIElementCopyAttributeValue(el, name, &v) != kAXErrorSuccess || !v) return @"";
    id object = CFBridgingRelease(v);
    return [object isKindOfClass:NSString.class] ? object : @"";
}

bool same(CFRange a, CFRange b) { return a.location == b.location && a.length == b.length; }

} // namespace

bool endsWithExpected(const std::wstring& found, const std::wstring& expected) {
    if (expected.empty() || found.size() < expected.size()) return false;
    const size_t from = found.size() - expected.size();
    // Apps that curl quotes as you type hold a different character than the one that was typed.
    const auto plain = [](wchar_t c) { return c == 0x2019 || c == 0x2018 ? L'\'' : c == 0x00A0 ? L' ' : c; };
    for (size_t i = 0; i < expected.size(); ++i) {
        if (plain(found[from + i]) != plain(expected[i])) return false;
    }
    return true;
}

MacTextSwap::~MacTextSwap() {
    if (judged_) CFRelease(judged_);
}

// AppKit's own text views advertise AXReplaceRangeWithText. Web content does too, but also speaks in text markers.
bool MacTextSwap::isStandardTextBox(AXUIElementRef el) {
    if (judged_ && CFEqual(judged_, el)) return judgedOk_;
    if (judged_) CFRelease(judged_);
    judged_ = static_cast<AXUIElementRef>(const_cast<void*>(CFRetain(el)));
    judgedOk_ = false;

    NSString* role = stringAttribute(el, kAXRoleAttribute);
    if (![role isEqualToString:NSAccessibilityTextFieldRole] && ![role isEqualToString:NSAccessibilityTextAreaRole] &&
        ![role isEqualToString:NSAccessibilityComboBoxRole]) return false;
    if ([stringAttribute(el, kAXSubroleAttribute) isEqualToString:NSAccessibilitySecureTextFieldSubrole]) return false;
    CFArrayRef names = nullptr;
    if (AXUIElementCopyParameterizedAttributeNames(el, &names) != kAXErrorSuccess || !names) return false;
    NSArray* list = CFBridgingRelease(names);
    bool replaces = false;
    for (NSString* name in list) {
        if ([name containsString:@"TextMarker"]) return false;
        replaces = replaces || [name isEqualToString:@"AXReplaceRangeWithText"];
    }
    judgedOk_ = replaces && settable(el, kAXSelectedTextAttribute) && settable(el, kAXSelectedTextRangeAttribute);
    return judgedOk_;
}

void MacTextSwap::avoidForNow(pid_t pid) {
    slowApp_ = pid;
    slowUntil_ = CFAbsoluteTimeGetCurrent() + kAvoidSlowApp;
}

MacTextSwap::Result MacTextSwap::replace(pid_t pid, const InjectionOp& op) {
    if (op.before.empty() || op.count <= 0 || static_cast<size_t>(op.count) > op.before.size() || pid <= 0 || pid == getpid()) {
        return Result::NotPossible;
    }
    const CFAbsoluteTime started = CFAbsoluteTimeGetCurrent();
    if (pid == slowApp_ && started < slowUntil_) return Result::NotPossible;
    for (wchar_t c : op.before) if (static_cast<uint32_t>(c) > 0xFFFF) return Result::NotPossible; // positions count UTF-16 units
    @autoreleasepool {
        Held<AXUIElementRef> app(AXUIElementCreateApplication(pid));
        if (!app) return Result::NotPossible;
        AXUIElementSetMessagingTimeout(app.get(), kTimeoutSeconds);
        Held<CFTypeRef> focused;
        const AXError found = AXUIElementCopyAttributeValue(app.get(), kAXFocusedUIElementAttribute, focused.out());
        if (found == kAXErrorCannotComplete) avoidForNow(pid);
        if (found != kAXErrorSuccess || !focused || CFGetTypeID(focused.get()) != AXUIElementGetTypeID()) return Result::NotPossible;
        const auto el = static_cast<AXUIElementRef>(focused.get());
        AXUIElementSetMessagingTimeout(el, kTimeoutSeconds);
        if (!isStandardTextBox(el)) return Result::NotPossible;

        // The app must agree about what is in front of the caret, down to the last key typed.
        const auto expected = static_cast<CFIndex>(op.before.size());
        CFRange caret = CFRangeMake(-1, 0);
        bool agrees = false, nearby = false, catchingUp = false;
        CFIndex firstSeen = -1;
        const CFAbsoluteTime giveUp = CFAbsoluteTimeGetCurrent() + kLastKeyWait;
        for (bool first = true; !agrees && (first || CFAbsoluteTimeGetCurrent() < giveUp); first = false) {
            if (!first) usleep(kLastKeyPauseUs);
            if (!caretRange(el, caret)) return Result::NotPossible;
            if (caret.length != 0) return Result::Refused; // an address bar completing what is being typed
            const CFIndex have = std::min(expected, caret.location);
            const std::wstring found = have > 0 ? textIn(el, CFRangeMake(caret.location - have, have)) : std::wstring();
            agrees = endsWithExpected(found, op.before);
            nearby = endsWithExpected(found, op.nearCaret());
            if (firstSeen < 0) firstSeen = caret.location;
            catchingUp = caret.location != firstSeen;
        }
        // The word is there and nothing is moving, but something before it is not as typed: the app reformats text, and
        // key events will do. If the caret is still moving, keys are still arriving and ours could overtake them.
        if (!agrees) return nearby && !catchingUp ? Result::NotPossible : Result::Refused;

        const CFRange old = CFRangeMake(caret.location - op.count, op.count);
        NSString* replacement = [[NSString alloc] initWithBytes:op.text.data()
                                                         length:op.text.size() * sizeof(wchar_t)
                                                       encoding:NSUTF32LittleEndianStringEncoding];
        if (!replacement) return Result::NotPossible;
        const CFRange finished = CFRangeMake(old.location + static_cast<CFIndex>(replacement.length), 0);

        // From here on the app may already have acted on a request it did not answer in time, so ask it what happened
        // rather than assume.
        const auto whereNow = [&](CFRange& now) {
            AXUIElementSetMessagingTimeout(el, kRecoverSeconds);
            return caretRange(el, now);
        };
        CFRange now = caret;
        Held<AXValueRef> range(AXValueCreate(kAXValueTypeCFRange, &old));
        if (AXUIElementSetAttributeValue(el, kAXSelectedTextRangeAttribute, range.get()) != kAXErrorSuccess) {
            avoidForNow(pid);
            // No answer at all: the request is still in the app's queue ahead of anything we could type.
            return !whereNow(now) || same(now, old) ? Result::SelectedForTyping : Result::NotPossible;
        }
        (void)AXUIElementSetAttributeValue(el, kAXSelectedTextAttribute, (__bridge CFStringRef)replacement);
        if (!whereNow(now) || same(now, finished) || !same(now, old)) return Result::Done;
        judgedOk_ = false; // it selects but does not replace: use keys in this box from now on
        return Result::SelectedForTyping;
    }
}
