#include "platform/mac/inject/mac_injector.h"
#include "platform/mac/hook/synthetic_filter.h"
#include "core/injection/token_validation.h"
#include "core/injection/priority_queue.h"
#include <chrono>
#include <mach/mach_time.h>
#include <time.h>
#include <algorithm>
#include <string>
#include <vector>
#include <atomic>
#include <pthread/qos.h>
#import <Cocoa/Cocoa.h>
#include <Carbon/Carbon.h>

static std::atomic<pid_t> gFrontmostPid{0};
static std::atomic<bool> gFrontIsBrowser{false};

// Safari, or anything built on Chromium: those ship a framework named after themselves, "Google Chrome Framework".
static bool isBrowserLike(NSRunningApplication* app) {
    if ([app.bundleIdentifier hasPrefix:@"com.apple.Safari"]) return true;
    NSURL* frameworks = [app.bundleURL URLByAppendingPathComponent:@"Contents/Frameworks"];
    if (!frameworks) return false;
    for (NSString* name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:frameworks.path error:nil]) {
        if ([name hasSuffix:@" Framework.framework"]) return true;
    }
    return false;
}

static void rememberFrontApp(NSRunningApplication* app) {
    if (!app) return;
    gFrontmostPid.store(app.processIdentifier);
    gFrontIsBrowser.store(isBrowserLike(app));
}

@interface FrontAppWatcher : NSObject
@end

@implementation FrontAppWatcher
- (instancetype)init {
    self = [super init];
    if (self) {
        rememberFrontApp([[NSWorkspace sharedWorkspace] frontmostApplication]);
        [[[NSWorkspace sharedWorkspace] notificationCenter] addObserver:self
                                                               selector:@selector(appActivated:)
                                                                   name:NSWorkspaceDidActivateApplicationNotification
                                                                 object:nil];
    }
    return self;
}
- (void)appActivated:(NSNotification*)note {
    rememberFrontApp(note.userInfo[NSWorkspaceApplicationKey]);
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

// Nobody presses two keys this close together. Dictation, text expanders and password managers do.
static constexpr uint64_t kFastestTypingNs = 2'000'000;
// Our key events reach the app by a shorter route than the user's, and on a busy Mac can overtake keys pressed a moment
// earlier. A direct replacement checks what has arrived; key events cannot, so they need a little more room.
static constexpr uint64_t kRoomForKeyEventsNs = 10'000'000;

void MacInjector::noteKey(uint64_t eventTimestamp) {
    // Event times are documented as nanoseconds, but on Apple Silicon they count in ticks of the system timer.
    static const mach_timebase_info_data_t base = [] { mach_timebase_info_data_t b; mach_timebase_info(&b); return b; }();
    const uint64_t nowNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const uint64_t asTicks = eventTimestamp * base.numer / base.denom;
    const auto away = [&](uint64_t t) { return t > nowNs ? t - nowNs : nowNs - t; };
    const uint64_t t = away(asTicks) < away(eventTimestamp) ? asTicks : eventTimestamp;
    sinceLastKeyNs_ = lastKeyNs_ != 0 && t >= lastKeyNs_ ? t - lastKeyNs_ : UINT64_MAX;
    lastKeyNs_ = t;
}

bool MacInjector::executeImmediate(const InjectionOp& op) {
    // Text arriving all at once: keys already on their way to the app would mix with ours. Leave it exactly as sent.
    if (sinceLastKeyNs_ < kFastestTypingNs && op.count > 0) return false;
    if (op.type == InjectionOp::MOVE_CARET) return true;
    const int backspaces = op.type == InjectionOp::TYPE_TEXT ? 0 : op.count;
    const std::wstring text = op.type == InjectionOp::BACKSPACE_N ? std::wstring() : op.text;
    if (!sink_ && !op.before.empty()) {
        switch (swap_.replace(gFrontmostPid.load(), op)) {
            case MacTextSwap::Result::Done: return true;
            case MacTextSwap::Result::SelectedForTyping: return postEdit(text.empty() ? 1 : 0, text, false);
            case MacTextSwap::Result::Refused: return false;
            case MacTextSwap::Result::NotPossible: break;
        }
    }
    if (sinceLastKeyNs_ < kRoomForKeyEventsNs && op.count > 0) return false;
    return postEdit(backspaces, text, sink_ ? releaseLastForTest_ : gFrontIsBrowser.load());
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

void MacInjector::post(CGEventRef e) {
    if (sink_) sink_(e);
    else postEvent(e);
}

bool MacInjector::postEdit(int backspaces, const std::wstring& text, bool releaseLast) {
    if (!backspaceDownEvent_ || !backspaceUpEvent_ || !unicodeDownEvent_ || !unicodeUpEvent_) return false;
    CGEventSetFlags(backspaceDownEvent_, 0);
    CGEventSetFlags(backspaceUpEvent_, 0);
    for (int i = 0; i < backspaces; ++i) {
        post(backspaceDownEvent_);
        if (!releaseLast) post(backspaceUpEvent_);
    }
    postText(text);
    if (releaseLast && backspaces > 0) post(backspaceUpEvent_);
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
