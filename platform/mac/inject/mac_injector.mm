#include "platform/mac/inject/mac_injector.h"
#include "platform/mac/hook/synthetic_filter.h"
#include "core/injection/token_validation.h"
#include "core/injection/priority_queue.h"
#include <chrono>
#include <algorithm>
#include <string>
#include <vector>
#include <atomic>
#include <pthread/qos.h>
#import <Cocoa/Cocoa.h>
#include <Carbon/Carbon.h>

static std::atomic<pid_t> gFrontmostPid{0};

@interface FrontAppWatcher : NSObject
@end

@implementation FrontAppWatcher
- (instancetype)init {
    self = [super init];
    if (self) {
        NSRunningApplication* front = [[NSWorkspace sharedWorkspace] frontmostApplication];
        if (front) {
            gFrontmostPid.store([front processIdentifier]);
        }
        [[[NSWorkspace sharedWorkspace] notificationCenter] addObserver:self
                                                               selector:@selector(appActivated:)
                                                                   name:NSWorkspaceDidActivateApplicationNotification
                                                                 object:nil];
    }
    return self;
}
- (void)appActivated:(NSNotification*)note {
    NSRunningApplication* app = note.userInfo[NSWorkspaceApplicationKey];
    if (app) {
        gFrontmostPid.store([app processIdentifier]);
    }
}
@end

static FrontAppWatcher* gWatcher = nil;

static void ensureFrontAppWatcher() {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        gWatcher = [[FrontAppWatcher alloc] init];
    });
}

static void postEvent(CGEventRef e) {
    pid_t targetPid = gFrontmostPid.load();
    if (targetPid <= 0) {
        NSRunningApplication* front = [[NSWorkspace sharedWorkspace] frontmostApplication];
        if (front) {
            targetPid = [front processIdentifier];
            gFrontmostPid.store(targetPid);
        }
    }
    if (targetPid > 0 && targetPid != getpid()) {
        CGEventPostToPid(targetPid, e);
    } else {
        CGEventPost(kCGSessionEventTap, e);
    }
}

MacInjector::MacInjector() {
    ensureFrontAppWatcher();
    eventSource_ = CGEventSourceCreate(kCGEventSourceStatePrivate);

    // Pre-allocate and warm up reusable CGEventRef handles at startup to eliminate
    // CoreGraphics/HIToolbox ~64ms lazy initialization on first fix and avoid per-event allocations.
    backspaceDownEvent_ = CGEventCreateKeyboardEvent(eventSource_, kVK_Delete, true);
    if (backspaceDownEvent_) {
        CGEventSetFlags(backspaceDownEvent_, 0);
        CGEventSetIntegerValueField(backspaceDownEvent_, kCGEventSourceUserData, kOurAppMagicTagValue);
    }
    backspaceUpEvent_ = CGEventCreateKeyboardEvent(eventSource_, kVK_Delete, false);
    if (backspaceUpEvent_) {
        CGEventSetFlags(backspaceUpEvent_, 0);
        CGEventSetIntegerValueField(backspaceUpEvent_, kCGEventSourceUserData, kOurAppMagicTagValue);
    }
    unicodeDownEvent_ = CGEventCreateKeyboardEvent(eventSource_, 0, true);
    if (unicodeDownEvent_) {
        CGEventSetFlags(unicodeDownEvent_, 0);
        CGEventSetIntegerValueField(unicodeDownEvent_, kCGEventSourceUserData, kOurAppMagicTagValue);
    }
    unicodeUpEvent_ = CGEventCreateKeyboardEvent(eventSource_, 0, false);
    if (unicodeUpEvent_) {
        CGEventSetFlags(unicodeUpEvent_, 0);
        CGEventSetIntegerValueField(unicodeUpEvent_, kCGEventSourceUserData, kOurAppMagicTagValue);
    }
}

MacInjector::~MacInjector() {
    stop();
    if (backspaceDownEvent_) { CFRelease(backspaceDownEvent_); backspaceDownEvent_ = nullptr; }
    if (backspaceUpEvent_) { CFRelease(backspaceUpEvent_); backspaceUpEvent_ = nullptr; }
    if (unicodeDownEvent_) { CFRelease(unicodeDownEvent_); unicodeDownEvent_ = nullptr; }
    if (unicodeUpEvent_) { CFRelease(unicodeUpEvent_); unicodeUpEvent_ = nullptr; }
    if (eventSource_) {
        CFRelease(eventSource_);
        eventSource_ = nullptr;
    }
}

void MacInjector::start() {
    if (running_) return;
    running_ = true;
    injectorThread_ = std::thread(&MacInjector::run, this);
}

void MacInjector::stop() {
    if (!running_) return;
    running_ = false;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        queue_.clear();
    }
    cv_.notify_all();
    if (injectorThread_.joinable()) {
        injectorThread_.join();
    }
}

void MacInjector::enqueue(const InjectionOp& op) {
    if (!running_) return;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (!running_) return;
        enqueueOp(queue_, op);
    }
    cv_.notify_one();
}

void MacInjector::clearQueue() {
    std::lock_guard<std::mutex> lock(queueMutex_);
    queue_.clear();
}

void MacInjector::setValidToken(InjectionOp::Source source, int token) {
    const int idx = static_cast<int>(source);
    if (idx >= 0 && idx < 4) {
        validTokens_[idx].store(token, std::memory_order_release);
    }
}

int MacInjector::getValidToken(InjectionOp::Source source) const {
    const int idx = static_cast<int>(source);
    if (idx >= 0 && idx < 4) {
        return validTokens_[idx].load(std::memory_order_acquire);
    }
    return 0;
}

bool MacInjector::executeImmediate(const InjectionOp& op) {
    switch (op.type) {
        case InjectionOp::BACKSPACE_N: return postEdit(op.count, {});
        case InjectionOp::TYPE_TEXT: return postEdit(0, op.text);
        case InjectionOp::REPLACE_TEXT: return postEdit(op.count, op.text);
        case InjectionOp::MOVE_CARET: break;
    }
    return true;
}

// CGEventKeyboardSetUnicodeString accepts several characters, so a whole corrected word goes out as one press.
static constexpr size_t kMaxUnicodeChunk = 16;

static void toUtf16(const std::wstring& in, std::vector<UniChar>& out) {
    out.clear();
    out.reserve(in.size());
    for (wchar_t wc : in) {
        uint32_t cp = static_cast<uint32_t>(wc);
        if (cp > 0xFFFF) {
            cp -= 0x10000;
            out.push_back(static_cast<UniChar>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<UniChar>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<UniChar>(cp));
        }
    }
}

void MacInjector::postText(const std::wstring& text) {
    if (text.empty()) return;

    // Fast stack buffer for words <= 64 UTF-16 units (zero heap allocations)
    UniChar stackUnits[64];
    size_t totalUnits = 0;
    std::vector<UniChar> heapUnits;
    UniChar* buf = stackUnits;

    if (text.size() * 2 <= 64) {
        for (wchar_t wc : text) {
            uint32_t cp = static_cast<uint32_t>(wc);
            if (cp > 0xFFFF) {
                cp -= 0x10000;
                stackUnits[totalUnits++] = static_cast<UniChar>(0xD800 + (cp >> 10));
                stackUnits[totalUnits++] = static_cast<UniChar>(0xDC00 + (cp & 0x3FF));
            } else {
                stackUnits[totalUnits++] = static_cast<UniChar>(cp);
            }
        }
    } else {
        toUtf16(text, heapUnits);
        buf = heapUnits.data();
        totalUnits = heapUnits.size();
    }

    for (size_t off = 0, n = 0; off < totalUnits; off += n) {
        n = std::min(kMaxUnicodeChunk, totalUnits - off);
        // Never split a surrogate pair across two events.
        if (n > 0 && off + n < totalUnits && (buf[off + n - 1] & 0xFC00) == 0xD800) {
            --n;
        }
        CGEventSetFlags(unicodeDownEvent_, 0);
        CGEventKeyboardSetUnicodeString(unicodeDownEvent_, n, &buf[off]);
        post(unicodeDownEvent_);
    }
}

static int editMode(); // EXPERIMENT
void MacInjector::post(CGEventRef e) {
    if (sink_) sink_(e);
    else if (editMode() == 3) CGEventPost(kCGSessionEventTap, e);
    else postEvent(e);
}

// Every press first, every release afterwards. An app redraws whenever it catches up with its events, so each one that
// stands between the first deletion and the finished word is a chance to see the word half fixed. Repeated presses
// without a release are what a held key looks like, so apps already cope with them.
// EXPERIMENT
static int editMode() { static const int m = getenv("INLINE_EDIT_MODE") ? atoi(getenv("INLINE_EDIT_MODE")) : 0; return m; }
static bool axReplace(int backspaces, const std::wstring& text) {
    const auto t0 = std::chrono::steady_clock::now();
    const char* why = "ok";
    auto us = [&] { return (long long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count(); };
    AXUIElementRef app = AXUIElementCreateApplication(gFrontmostPid.load());
    AXUIElementSetMessagingTimeout(app, 0.05f);
    CFTypeRef el = nullptr, rv = nullptr;
    bool done = false;
    long long looked = 0;
    if (AXUIElementCopyAttributeValue(app, kAXFocusedUIElementAttribute, &el) != kAXErrorSuccess || !el) why = "no element";
    else {
        AXUIElementRef e = (AXUIElementRef)el;
        static CFTypeRef described = nullptr;
        if (!described || !CFEqual(described, el)) {
            described = CFRetain(el);
            CFArrayRef a = nullptr, b = nullptr;
            AXUIElementCopyParameterizedAttributeNames(e, &a);
            Boolean textSet = false, rangeSet = false;
            AXUIElementIsAttributeSettable(e, kAXSelectedTextAttribute, &textSet);
            AXUIElementIsAttributeSettable(e, kAXSelectedTextRangeAttribute, &rangeSet);
            NSLog(@"[ ax ] text settable %d range settable %d params %@", textSet, rangeSet, [(__bridge NSArray*)a componentsJoinedByString:@" "]);
            (void)b;
        }
        CFRange sel{};
        if (AXUIElementCopyAttributeValue(e, kAXSelectedTextRangeAttribute, &rv) != kAXErrorSuccess || !rv) why = "no range";
        else {
            AXValueGetValue((AXValueRef)rv, kAXValueTypeCFRange, &sel);
            looked = us();
            CFRange want = CFRangeMake(sel.location - backspaces, backspaces);
            AXValueRef w = AXValueCreate(kAXValueTypeCFRange, &want);
            CFStringRef s = (__bridge_retained CFStringRef)[[NSString alloc] initWithBytes:text.data() length:text.size() * sizeof(wchar_t) encoding:NSUTF32LittleEndianStringEncoding];
            if (want.location < 0 || sel.length) why = "bad range";
            else if (AXUIElementSetAttributeValue(e, kAXSelectedTextRangeAttribute, w) != kAXErrorSuccess) why = "range refused";
            else if (AXUIElementSetAttributeValue(e, kAXSelectedTextAttribute, s) != kAXErrorSuccess) why = "text refused";
            else done = true;
            CFRelease(s); CFRelease(w);
        }
    }
    if (rv) CFRelease(rv);
    if (el) CFRelease(el);
    CFRelease(app);
    static int n = 0;
    if (n++ < 6) NSLog(@"[ ax ] %s looked %lld total %lld us", why, looked, us());
    return done;
}

bool MacInjector::postEdit(int backspaces, const std::wstring& text) {
    if (!backspaceDownEvent_ || !backspaceUpEvent_ || !unicodeDownEvent_ || !unicodeUpEvent_) return false;
    const int mode = editMode(); // 0 pairs, 1 no-repeat downs then ups, 2 accessibility, 3 as 0 but through the session tap
    if (mode == 2 && !sink_ && axReplace(backspaces, text)) return true;
    CGEventSetFlags(backspaceDownEvent_, 0);
    for (int i = 0; i < backspaces; ++i) {
        CGEventSetIntegerValueField(backspaceDownEvent_, kCGKeyboardEventAutorepeat, 0);
        post(backspaceDownEvent_);
        if (mode != 1) post(backspaceUpEvent_);
    }
    postText(text);
    if (backspaces > 0 && mode == 1) {
        CGEventSetFlags(backspaceUpEvent_, 0);
        post(backspaceUpEvent_);
    }
    if (!text.empty()) {
        CGEventSetFlags(unicodeUpEvent_, 0);
        post(unicodeUpEvent_);
    }
    return true;
}

void MacInjector::run() {
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    while (running_) {
        InjectionOp op;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            cv_.wait(lock, [this]() {
                return !running_ || !queue_.empty();
            });
            if (!running_) break;
            op = queue_.front();
            queue_.pop_front();
        }

        int currentToken = getValidToken(op.source);
        if (!shouldApplyOp(op, currentToken)) {
            continue; // stale op, drop silently
        }

        (void)executeImmediate(op);
    }
}
