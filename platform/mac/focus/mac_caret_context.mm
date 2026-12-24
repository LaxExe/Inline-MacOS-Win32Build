#include "platform/mac/focus/mac_caret_context.h"
#include "platform/mac/caret/mac_caret_tracker.h"
#include "platform/mac/caret/secure_field_classifier.h"
#import <ApplicationServices/ApplicationServices.h>
#import <Cocoa/Cocoa.h>
#include <chrono>
#include <pthread/qos.h>
#include <vector>

namespace {

constexpr CFIndex kTailUnits = 200;
constexpr auto kSettle = std::chrono::milliseconds(12);   // let the app act on the key or click first
constexpr auto kConfirm = std::chrono::milliseconds(70);  // second look, for apps that update late
constexpr float kAxTimeoutSeconds = 0.25f;

// Owns one Core Foundation reference.
template <typename T>
class CFHolder {
public:
    CFHolder() = default;
    explicit CFHolder(T ref) : ref_(ref) {}
    CFHolder(const CFHolder&) = delete;
    CFHolder& operator=(const CFHolder&) = delete;
    ~CFHolder() { if (ref_) CFRelease(ref_); }
    T get() const { return ref_; }
    explicit operator bool() const { return ref_ != nullptr; }

private:
    T ref_ = nullptr;
};

CFTypeRef copyAttribute(AXUIElementRef el, CFStringRef name, CFTypeID type) {
    CFTypeRef v = nullptr;
    if (AXUIElementCopyAttributeValue(el, name, &v) != kAXErrorSuccess || !v) return nullptr;
    if (CFGetTypeID(v) == type) return v;
    CFRelease(v);
    return nullptr;
}

// Chromium and Electron often answer for their window before they answer for the app.
AXUIElementRef copyFocusedElement(AXUIElementRef app) {
    if (CFTypeRef el = copyAttribute(app, kAXFocusedUIElementAttribute, AXUIElementGetTypeID())) return static_cast<AXUIElementRef>(el);
    CFHolder<AXUIElementRef> window(static_cast<AXUIElementRef>(copyAttribute(app, kAXFocusedWindowAttribute, AXUIElementGetTypeID())));
    if (!window) return nullptr;
    AXUIElementSetMessagingTimeout(window.get(), kAxTimeoutSeconds);
    return static_cast<AXUIElementRef>(copyAttribute(window.get(), kAXFocusedUIElementAttribute, AXUIElementGetTypeID()));
}

std::wstring wide(CFStringRef s) {
    if (!s) return {};
    const CFIndex n = CFStringGetLength(s);
    std::vector<UniChar> units(static_cast<size_t>(n));
    CFStringGetCharacters(s, CFRangeMake(0, n), units.data());
    return {units.begin(), units.end()};
}

std::string narrow(CFStringRef s) {
    char buf[128] = {};
    return s && CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8) ? buf : "";
}

CaretProbe textBeforeCaret(AXUIElementRef el) {
    CaretProbe out;
    out.status = CaretProbe::Status::Unavailable;

    CFHolder<CFStringRef> role(static_cast<CFStringRef>(copyAttribute(el, kAXRoleAttribute, CFStringGetTypeID())));
    CFHolder<CFStringRef> subrole(static_cast<CFStringRef>(copyAttribute(el, kAXSubroleAttribute, CFStringGetTypeID())));
    if (isSecureFieldRole(narrow(role.get()), narrow(subrole.get()))) return out;

    CFHolder<CFStringRef> value(static_cast<CFStringRef>(copyAttribute(el, kAXValueAttribute, CFStringGetTypeID())));
    const CFIndex valueLength = value ? CFStringGetLength(value.get()) : -1;

    CFRange selection = CFRangeMake(-1, 0);
    CFHolder<AXValueRef> range(static_cast<AXValueRef>(copyAttribute(el, kAXSelectedTextRangeAttribute, AXValueGetTypeID())));
    const bool hasRange = range && AXValueGetValue(range.get(), kAXValueTypeCFRange, &selection) && selection.location >= 0;

    if (valueLength == 0) { // an empty field needs no caret position
        out.status = CaretProbe::Status::Known;
        return out;
    }
    // Chromium reports position 0 while its real position is still on the way. In a field that has text, "at the
    // very start" and "not ready yet" look the same, so neither is trusted.
    if (!hasRange || selection.location == 0) return out;

    const CFIndex start = std::max<CFIndex>(0, selection.location - kTailUnits);
    CFRange want = CFRangeMake(start, selection.location - start);
    std::wstring text;
    if (value && selection.location <= valueLength) {
        CFHolder<CFStringRef> part(CFStringCreateWithSubstring(kCFAllocatorDefault, value.get(), want));
        text = wide(part.get());
    } else if (CFHolder<AXValueRef> param(AXValueCreate(kAXValueTypeCFRange, &want)); param) {
        CFTypeRef s = nullptr;
        if (AXUIElementCopyParameterizedAttributeValue(el, kAXStringForRangeParameterizedAttribute, param.get(), &s) == kAXErrorSuccess && s) {
            if (CFGetTypeID(s) == CFStringGetTypeID()) text = wide(static_cast<CFStringRef>(s));
            CFRelease(s);
        }
    }
    if (static_cast<CFIndex>(text.size()) != want.length) return out; // the app contradicted itself
    out.status = CaretProbe::Status::Known;
    out.textBefore = std::move(text);
    out.truncated = start > 0;
    return out;
}

} // namespace

MacCaretContext::MacCaretContext(std::function<uint32_t()> charsSinceJump, std::function<void()> focusMoved)
    : charsSinceJump_(std::move(charsSinceJump)), focusMoved_(std::move(focusMoved)) {}

MacCaretContext::~MacCaretContext() {
    stop();
    if (lastFocus_) CFRelease(lastFocus_);
}

void MacCaretContext::watchFrontmostApp() {
    if (auto old = static_cast<AXObserverRef>(observer_)) {
        CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(old), kCFRunLoopCommonModes);
        CFRelease(old);
        observer_ = nullptr;
    }
    const pid_t pid = [[[NSWorkspace sharedWorkspace] frontmostApplication] processIdentifier];
    if (pid <= 0 || pid == getpid()) return;
    AXObserverRef observer = nullptr;
    const auto callback = [](AXObserverRef, AXUIElementRef, CFStringRef, void* context) {
        auto* self = static_cast<MacCaretContext*>(context);
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->focusEvent_ = true;
        }
        self->cv_.notify_one();
    };
    if (AXObserverCreate(pid, callback, &observer) != kAXErrorSuccess) return;
    CFHolder<AXUIElementRef> app(AXUIElementCreateApplication(pid));
    AXUIElementSetMessagingTimeout(app.get(), kAxTimeoutSeconds);
    AXObserverAddNotification(observer, app.get(), kAXFocusedUIElementChangedNotification, this);
    CFRunLoopAddSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(observer), kCFRunLoopCommonModes);
    observer_ = observer;
}

void MacCaretContext::rememberFocus(const void* element) {
    if (element) CFRetain(element);
    if (lastFocus_) CFRelease(lastFocus_);
    lastFocus_ = element;
}

// Apps also announce "focus" for the highlighted row of a suggestion list while the user keeps typing.
bool MacCaretContext::focusReallyMoved() {
    @autoreleasepool {
        const pid_t pid = [[[NSWorkspace sharedWorkspace] frontmostApplication] processIdentifier];
        if (pid <= 0 || pid == getpid()) return false;
        CFHolder<AXUIElementRef> app(AXUIElementCreateApplication(pid));
        AXUIElementSetMessagingTimeout(app.get(), kAxTimeoutSeconds);
        CFHolder<AXUIElementRef> now(copyFocusedElement(app.get()));
        if (!now || (lastFocus_ && CFEqual(now.get(), lastFocus_))) return false;
        CFHolder<CFStringRef> role(static_cast<CFStringRef>(copyAttribute(now.get(), kAXRoleAttribute, CFStringGetTypeID())));
        const std::string name = narrow(role.get());
        if (name == "AXRow" || name == "AXCell" || name == "AXMenuItem" || name == "AXStaticText" || name == "AXList") return false;
        rememberFocus(now.get());
        return true;
    }
}

void MacCaretContext::start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_) return;
    running_ = true;
    thread_ = std::thread(&MacCaretContext::workerMain, this);
}

void MacCaretContext::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_) return;
        running_ = false;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (auto old = static_cast<AXObserverRef>(observer_)) { // before this object can go away
        CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(old), kCFRunLoopCommonModes);
        CFRelease(old);
        observer_ = nullptr;
    }
}

void MacCaretContext::setOwnFieldInspector(std::function<bool(PlatformRuntime::OwnField&)> fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    ownField_ = std::move(fn);
}

void MacCaretContext::requestProbe(uint64_t jumpId) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        wanted_ = jumpId;
    }
    cv_.notify_one();
}

CaretProbe MacCaretContext::probeResult(uint64_t jumpId) {
    std::lock_guard<std::mutex> lock(mutex_);
    return answered_ == jumpId ? answer_ : CaretProbe{};
}

CaretProbe MacCaretContext::look() {
    CaretProbe out;
    out.status = CaretProbe::Status::Unavailable;
    @autoreleasepool {
        const pid_t pid = [[[NSWorkspace sharedWorkspace] frontmostApplication] processIdentifier];
        if (pid <= 0) return out;
        if (pid == getpid()) { // querying our own Qt widgets through Accessibility from another thread can crash
            std::function<bool(PlatformRuntime::OwnField&)> inspect;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                inspect = ownField_;
            }
            PlatformRuntime::OwnField field;
            if (inspect && inspect(field) && field.known && !field.isPassword) {
                out.status = CaretProbe::Status::Known;
                out.textBefore = std::move(field.textBefore);
            }
            return out;
        }
        MacCaretTracker::enableChromiumAccessibilityIfNeeded(pid);
        CFHolder<AXUIElementRef> app(AXUIElementCreateApplication(pid));
        if (!app) return out;
        AXUIElementSetMessagingTimeout(app.get(), kAxTimeoutSeconds);
        CFHolder<AXUIElementRef> focused(copyFocusedElement(app.get()));
        if (!focused) return out;
        rememberFocus(focused.get());
        AXUIElementSetMessagingTimeout(focused.get(), kAxTimeoutSeconds);
        return textBeforeCaret(focused.get());
    }
}

void MacCaretContext::workerMain() {
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    uint64_t done = 0;
    std::unique_lock<std::mutex> lock(mutex_);
    while (running_) {
        cv_.wait(lock, [&] { return !running_ || wanted_ != done || focusEvent_; });
        if (focusEvent_ && wanted_ == done) {
            focusEvent_ = false;
            lock.unlock();
            if (focusReallyMoved()) focusMoved_(); // asks for a fresh look through requestProbe()
            lock.lock();
            continue;
        }
        focusEvent_ = false; // the look below covers it
        for (const auto pause : {kSettle, kConfirm}) {
            const uint64_t id = wanted_;
            if (cv_.wait_for(lock, pause, [&] { return !running_ || wanted_ != id; })) break; // the caret moved again
            lock.unlock();
            CaretProbe seen = look();
            seen.typedByEnd = charsSinceJump_();
            lock.lock();
            if (!running_ || wanted_ != id) break;
            done = id;
            // An app that knew its text a moment ago and has nothing to say now is busier, not more accurate.
            const bool worse = answered_ == id && answer_.status == CaretProbe::Status::Known &&
                               seen.status != CaretProbe::Status::Known;
            if (!worse) {
                answered_ = id;
                answer_ = std::move(seen);
            }
        }
    }
}
