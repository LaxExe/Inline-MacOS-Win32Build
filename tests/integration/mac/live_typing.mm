// End to end on macOS: a separate process owns real text fields, key events enter at the HID level, and the complete
// Inline runtime (event tap, Accessibility, engine, injector) runs exactly as it does in the app.
#include <gtest/gtest.h>
#include "platform/mac/permissions.h"
#include "platform/platform_runtime.h"
#include "tests/integration/flicker_page.h"
#include "tests/unit/engine_harness.h"
#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <thread>
#include <unistd.h>

enum Field { kTextField = 0, kTextView = 1, kSecretBox = 2 };

// ----- target process: obeys "focus N", "set N text", "caret N pos", "get N" on stdin --------------------------------

@interface Target : NSObject <NSApplicationDelegate>
@property NSWindow* window;
@property NSArray<NSView*>* boxes;
// How long, and across how many screen updates, a fix in the text view was visibly unfinished.
@property (copy) NSString* heard;
@property BOOL fixing;
@property NSUInteger lastLength, fixes, halfUpdates;
@property CFTimeInterval fixStart, totalTime, worstTime;
@end
@implementation Target
- (void)applicationDidFinishLaunching:(NSNotification*)note {
    (void)note;
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 700, 420)
                                              styleMask:NSWindowStyleMaskTitled
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    NSTextField* field = [[NSTextField alloc] initWithFrame:NSMakeRect(10, 370, 680, 26)];
    NSTextView* view = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 660, 260)];
    view.allowsUndo = YES;
    view.automaticSpellingCorrectionEnabled = NO;
    view.automaticTextReplacementEnabled = NO;
    view.automaticQuoteSubstitutionEnabled = NO;
    view.automaticDashSubstitutionEnabled = NO;
    NSScrollView* scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(10, 90, 680, 260)];
    scroll.documentView = view;
    NSSecureTextField* secret = [[NSSecureTextField alloc] initWithFrame:NSMakeRect(10, 40, 680, 26)];
    for (NSView* v in @[field, scroll, secret]) [self.window.contentView addSubview:v];
    self.boxes = @[field, view, secret];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(textChanged:) name:NSTextDidChangeNotification object:view];
    CFRunLoopObserverRef commits = CFRunLoopObserverCreateWithHandler(nullptr, kCFRunLoopBeforeWaiting, true, INT_MAX,
        ^(CFRunLoopObserverRef, CFRunLoopActivity) { if (self.fixing) self.halfUpdates += 1; });
    CFRunLoopAddObserver(CFRunLoopGetMain(), commits, kCFRunLoopCommonModes);
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    std::thread([self] {
        char line[8192];
        while (std::fgets(line, sizeof(line), stdin)) {
            NSString* cmd = [[NSString stringWithUTF8String:line] stringByTrimmingCharactersInSet:NSCharacterSet.newlineCharacterSet];
            dispatch_sync(dispatch_get_main_queue(), ^{ [self run:cmd]; });
        }
        _exit(0);
    }).detach();
}
- (void)textChanged:(NSNotification*)note {
    NSString* s = ((NSTextView*)note.object).string;
    self.heard = [s copy];
    const CFTimeInterval now = NSProcessInfo.processInfo.systemUptime;
    if (!self.fixing && s.length < self.lastLength) {
        self.fixing = YES;
        self.fixStart = now;
    } else if (self.fixing && [s hasSuffix:@" "]) {
        self.fixing = NO;
        self.fixes += 1;
        self.totalTime += now - self.fixStart;
        self.worstTime = MAX(self.worstTime, now - self.fixStart);
    }
    self.lastLength = s.length;
}
- (void)run:(NSString*)cmd {
    NSArray<NSString*>* parts = [cmd componentsSeparatedByString:@"|"];
    NSView* box = self.boxes[(NSUInteger)[parts[1] intValue]];
    const BOOL isView = [box isKindOfClass:NSTextView.class];
    NSString* arg = parts.count > 2 ? parts[2] : @"";
    NSString* reply = @"ok";
    if ([parts[0] isEqualToString:@"focus"]) {
        [NSApp activateIgnoringOtherApps:YES];
        [self.window makeFirstResponder:box];
        NSText* editor = isView ? (NSText*)box : [(NSTextField*)box currentEditor];
        editor.selectedRange = NSMakeRange(editor.string.length, 0);
    } else if ([parts[0] isEqualToString:@"set"]) {
        if (isView) ((NSTextView*)box).string = arg;
        else ((NSTextField*)box).stringValue = arg;
    } else if ([parts[0] isEqualToString:@"caret"]) {
        NSText* editor = isView ? (NSText*)box : [(NSTextField*)box currentEditor];
        editor.selectedRange = NSMakeRange((NSUInteger)arg.intValue, 0);
    } else if ([parts[0] isEqualToString:@"get"]) {
        reply = isView ? ((NSTextView*)box).string : ((NSTextField*)box).stringValue;
        reply = [reply stringByReplacingOccurrencesOfString:@"\n" withString:@"\\n"];
    } else if ([parts[0] isEqualToString:@"heard"]) { // what the app was last told its text is
        reply = self.heard ?: @"";
    } else if ([parts[0] isEqualToString:@"complete"]) {
        NSText* editor = (NSText*)box;
        const NSUInteger at = editor.selectedRange.location;
        [editor replaceCharactersInRange:NSMakeRange(at, 0) withString:arg];
        editor.selectedRange = NSMakeRange(at, arg.length);
    } else if ([parts[0] isEqualToString:@"undo"]) {
        [((NSTextView*)box).undoManager undo];
        reply = ((NSTextView*)box).string;
    } else if ([parts[0] isEqualToString:@"flicker"]) {
        reply = [NSString stringWithFormat:@"fix:%lu half:%lu avg:%.0f max:%.0f;", self.fixes, self.halfUpdates,
                 1e6 * self.totalTime / MAX(self.fixes, 1u), 1e6 * self.worstTime];
        self.fixing = NO;
        self.fixes = self.halfUpdates = self.lastLength = 0;
        self.totalTime = self.worstTime = 0;
    }
    std::printf("%s\n", reply.UTF8String);
    std::fflush(stdout);
}
@end

static int runTarget() {
    [NSUserDefaults.standardUserDefaults registerDefaults:@{
        @"NSAutomaticSpellingCorrectionEnabled": @NO, @"NSAutomaticCapitalizationEnabled": @NO,
        @"NSAutomaticPeriodSubstitutionEnabled": @NO, @"NSAutomaticInlinePredictionEnabled": @NO,
        @"NSAutomaticTextCompletionEnabled": @NO}];
    NSApplication* app = NSApplication.sharedApplication;
    app.activationPolicy = NSApplicationActivationPolicyRegular;
    static Target* target = [Target new];
    app.delegate = target;
    [app run];
    return 0;
}

// ----- test process -----------------------------------------------------------------------------------------------

namespace {

struct Live : ::testing::Test {
    static inline std::unique_ptr<PlatformRuntime> rt;
    static inline FILE* toTarget = nullptr;
    static inline FILE* fromTarget = nullptr;
    static inline NSTask* task = nil;
    static inline int delayMs = 6;
    static inline bool external = false;

    static void SetUpTestSuite() {
        if (task) return;
        external = std::getenv("INLINE_E2E_EXTERNAL") != nullptr;
        ASSERT_TRUE(AXIsProcessTrusted()) << "this process needs Accessibility permission";
        NSPipe *in = [NSPipe pipe], *out = [NSPipe pipe];
        task = [NSTask new];
        task.executableURL = [NSURL fileURLWithPath:NSProcessInfo.processInfo.arguments[0]];
        task.arguments = @[@"--target"];
        task.standardInput = in;
        task.standardOutput = out;
        ASSERT_TRUE([task launchAndReturnError:nil]);
        toTarget = fdopen(dup(in.fileHandleForWriting.fileDescriptor), "w");
        fromTarget = fdopen(dup(out.fileHandleForReading.fileDescriptor), "r");
        usleep(1500000);
        if (external) return; // Inline.app is already running and does the correcting
        rt = PlatformRuntime::create();
        ASSERT_TRUE(rt->engine().loadDictionaries("dictionaries/frequency_dictionary_en_82_765.txt",
                                                  "dictionaries/frequency_bigramdictionary_en_243_342.txt"));
        dispatch_sync(dispatch_get_main_queue(), ^{ rt->start(); });
        usleep(500000);
        ASSERT_TRUE(isLiveEventTapAttached()) << "event tap was refused";
    }
    void SetUp() override {
        if (!rt) GTEST_SKIP();
        delayMs = 6;
        rt->engine().setConfig(AppConfig{});
        for (int f : {kTextField, kTextView, kSecretBox}) ask("set|" + std::to_string(f) + "|");
        rt->engine().requestClear();
    }
    static std::string ask(const std::string& cmd) {
        std::fprintf(toTarget, "%s\n", cmd.c_str());
        std::fflush(toTarget);
        char line[16384] = {};
        if (!std::fgets(line, sizeof(line), fromTarget)) return "<target gone>";
        std::string s = line;
        while (!s.empty() && s.back() == '\n') s.pop_back();
        return s;
    }
    static void focus(int f) {
        ask("focus|" + std::to_string(f));
        usleep(120000);
        rt->engine().notifyCaretJump(CaretJump::Focus);
        usleep(160000);
    }
    static std::string textOf(int f) {
        std::string last;
        for (int stable = 0, i = 0; stable < 4 && i < 150; ++i) {
            usleep(20000);
            const std::string now = ask("get|" + std::to_string(f));
            stable = now == last ? stable + 1 : 0;
            last = now;
        }
        return last;
    }

    static void key(CGKeyCode code, CGEventFlags flags = 0) {
        for (bool down : {true, false}) {
            CGEventRef e = CGEventCreateKeyboardEvent(nullptr, code, down);
            CGEventSetFlags(e, flags);
            CGEventPost(kCGHIDEventTap, e);
            CFRelease(e);
        }
        usleep(static_cast<useconds_t>(delayMs * 1000));
    }
    static void type(const std::string& s) {
        static const std::map<char, std::pair<CGKeyCode, bool>> kKeys = [] {
            std::map<char, std::pair<CGKeyCode, bool>> m;
            const CGKeyCode letters[] = {kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F, kVK_ANSI_G,
                kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L, kVK_ANSI_M, kVK_ANSI_N, kVK_ANSI_O, kVK_ANSI_P,
                kVK_ANSI_Q, kVK_ANSI_R, kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U, kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X, kVK_ANSI_Y, kVK_ANSI_Z};
            for (int i = 0; i < 26; ++i) {
                m[static_cast<char>('a' + i)] = {letters[i], false};
                m[static_cast<char>('A' + i)] = {letters[i], true};
            }
            m[' '] = {kVK_Space, false}; m['.'] = {kVK_ANSI_Period, false}; m[','] = {kVK_ANSI_Comma, false};
            m['?'] = {kVK_ANSI_Slash, true}; m['!'] = {kVK_ANSI_1, true}; m['\b'] = {kVK_Delete, false}; m['\n'] = {kVK_Return, false};
            return m;
        }();
        for (char c : s) {
            const auto [code, shift] = kKeys.at(c);
            key(code, shift ? kCGEventFlagMaskShift : static_cast<CGEventFlags>(0));
        }
    }
};

struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    size_t below(size_t n) { return static_cast<size_t>(next() % n); }
};

} // namespace

// Against the packaged app: started separately with a shortcut configured (see mac-live.yml).
struct PackagedApp : Live {
    void SetUp() override { if (!external) GTEST_SKIP(); }
    static void arrive(int f) {
        ask("focus|" + std::to_string(f == kTextField ? kTextView : kTextField));
        usleep(200000);
        ask("focus|" + std::to_string(f));
        usleep(400000);
    }
};
TEST_F(PackagedApp, CorrectsExpandsAndUndoes) {
    ask("set|1|");
    arrive(kTextView);
    type("I saw teh cat. omw ");
    EXPECT_EQ(textOf(kTextView), "I saw the cat. On my way ");
    type("\b");
    EXPECT_EQ(textOf(kTextView), "I saw the cat. omw");
}
TEST_F(PackagedApp, LeavesHalfSeenWordsAlone) {
    ask("set|1|my wo");
    arrive(kTextView);
    type("rld and teh ");
    EXPECT_EQ(textOf(kTextView), "my world and the ");
}

// Every test below reaches the engine through a real keyboard layout, whichever one is active.
TEST_F(Live, TextShortcutsExpandInARealApp) {
    AppConfig cfg;
    cfg.replacements = {{"addr", "12 King Street West, Toronto, ON M5H 1A1"}};
    rt->engine().setConfig(cfg);
    focus(kTextView);
    type("send it to addr, ok");
    EXPECT_EQ(textOf(kTextView), "Send it to 12 King Street West, Toronto, ON M5H 1A1, ok");
}
TEST_F(Live, CorrectsInFieldsAndTextViews) {
    for (int f : {kTextField, kTextView}) {
        focus(f);
        type("I saw teh cat and recieved it. ");
        EXPECT_EQ(textOf(f), "I saw the cat and received it. ") << f;
    }
}
TEST_F(Live, BackspaceUndoes) {
    focus(kTextView);
    type("I saw teh ");
    EXPECT_EQ(textOf(kTextView), "I saw the ");
    type("\b");
    EXPECT_EQ(textOf(kTextView), "I saw teh");
}
TEST_F(Live, TheAppIsToldAboutAFixAndCanUndoIt) {
    focus(kTextView);
    type("I saw teh ");
    EXPECT_EQ(textOf(kTextView), "I saw the ");
    EXPECT_EQ(ask("heard|1"), "I saw the ") << "a form would submit the misspelt text";
    EXPECT_NE(ask("undo|1"), "I saw the ");
}
TEST_F(Live, NeverEditsAroundTextTheAppFilledInItself) {
    focus(kTextView);
    type("so teh");
    textOf(kTextView);
    ask("complete|1|ory"); // autocomplete: "so teh[ory]"
    type(" ");
    EXPECT_EQ(textOf(kTextView), "So teh ");
}
TEST_F(Live, FixesInsideAParagraphLeaveTheRestAlone) {
    ask("set|1|first  last");
    focus(kTextView);
    ask("caret|1|6");
    rt->engine().notifyCaretJump(CaretJump::Click);
    usleep(200000);
    type("recieve ");
    EXPECT_EQ(textOf(kTextView), "first receive  last");
}
// Whether a word sent at machine speed is fixed or left as it is does not matter. Mixing it up would.
static std::string firstScrambledWord(const std::string& text, const std::string& raw, const std::string& fixed) {
    std::istringstream t(text), r(raw), f(fixed);
    for (std::string a, b, c; r >> b && f >> c;) {
        if (!(t >> a)) return "(missing) " + b;
        if (a != b && a != c) return a;
    }
    std::string extra;
    return t >> extra ? extra : "";
}
TEST_F(Live, TextSentByAnotherProgramIsNeverScrambled) {
    const std::string raw = "I saw teh cat and recieved it becuase thier dog definately ran alot alot teh teh teh end.";
    const std::string fixed = "I saw the cat and received it because their dog definitely ran a_lot a_lot the the the end.";
    for (int round = 0; round < 4; ++round) {
        ask("set|1|");
        rt->engine().requestClear();
        focus(kTextView);
        delayMs = round * 2; // 0 to 6 ms between keys
        type(raw);
        std::string text = textOf(kTextView);
        for (size_t i; (i = text.find("a lot")) != std::string::npos;) text.replace(i, 5, "a_lot");
        EXPECT_EQ(firstScrambledWord(text, raw, fixed), "") << text;
        delayMs = 30;
        type(" now teh "); // a person typing afterwards is corrected again
        const std::string after = textOf(kTextView);
        EXPECT_EQ(after.substr(after.size() - 9), " Now the ") << after;
    }
}
TEST_F(Live, EnterNeverCorrects) {
    focus(kTextView);
    type("I saw teh\nand teh ");
    EXPECT_EQ(textOf(kTextView), "I saw teh\\nAnd the ");
}
TEST_F(Live, PasswordsAreNeverTouched) {
    focus(kSecretBox);
    type("teh recieve ");
    EXPECT_EQ(textOf(kSecretBox), "teh recieve ");
    // macOS withholds these keys from every app, so the engine may still hold the previous field's text. What it must
    // not hold is any of the password.
    const std::wstring held = rt->engine().trackedTextForTest();
    EXPECT_EQ(held.find(L"recieve"), std::wstring::npos) << std::string(held.begin(), held.end());
    EXPECT_EQ(held.find(L"receive"), std::wstring::npos) << std::string(held.begin(), held.end());
    focus(kTextView);
    type("so recieve ");
    EXPECT_EQ(textOf(kTextView), "So receive ") << "typing must work again after leaving the password box";
}
TEST_F(Live, FinishingAWordAfterMovingTheCaretNeverDamagesIt) {
    for (const char* w : {"world", "tomorrow", "interesting", "receive", "meeting", "people", "question", "different"}) {
        const std::string word = w;
        const size_t cut = word.size() / 2;
        ask("set|1|my " + word.substr(0, cut));
        focus(kTextView);
        type(word.substr(cut) + " ");
        EXPECT_EQ(textOf(kTextView), "my " + word + " ");
    }
}
TEST_F(Live, BackspacingIntoAnEarlierWordContinuesIt) {
    focus(kTextView);
    type("hello wo \brld ");
    EXPECT_EQ(textOf(kTextView), "Hello world ");
}
TEST_F(Live, ArrowKeysIntoAWordNeverDamageIt) {
    focus(kTextView);
    type("see tomow");
    key(kVK_LeftArrow, kCGEventFlagMaskSecondaryFn | kCGEventFlagMaskNumericPad);
    usleep(200000);
    type("rro");
    key(kVK_End, kCGEventFlagMaskSecondaryFn);
    ask("caret|1|12");
    rt->engine().notifyCaretJump(CaretJump::Click);
    usleep(200000);
    type(" teh ");
    EXPECT_EQ(textOf(kTextView), "See tomorrow the ");
}
TEST_F(Live, FirstWordAfterAClickIsStillCorrected) {
    ask("set|1|I saw ");
    focus(kTextView);
    type("teh ");
    EXPECT_EQ(textOf(kTextView), "I saw the ");
}
TEST_F(Live, ClickingMidSentenceDoesNotCapitalize) {
    ask("set|1|I saw  cat");
    focus(kTextView);
    ask("caret|1|6");
    rt->engine().notifyCaretJump(CaretJump::Click);
    usleep(200000);
    type("all ");
    EXPECT_EQ(textOf(kTextView), "I saw all  cat");
}
TEST_F(Live, OptionBackspaceDeletesTheWordAndStaysInStep) {
    focus(kTextView);
    type("hello tomo");
    key(kVK_Delete, kCGEventFlagMaskAlternate);
    usleep(200000);
    type("teh ");
    EXPECT_EQ(textOf(kTextView), "Hello the ");
}
TEST_F(Live, ScrollingDoesNotForgetTheWord) {
    focus(kTextView);
    type("I saw te");
    CGEventRef scroll = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine, 1, -1);
    CGEventPost(kCGHIDEventTap, scroll);
    CFRelease(scroll);
    usleep(150000);
    type("h ");
    EXPECT_EQ(textOf(kTextView), "I saw the ");
}
TEST_F(Live, NamesAndModernWordsAreLeftAlone) {
    focus(kTextView);
    type("so anjali took a selfie in the usa ");
    EXPECT_EQ(textOf(kTextView), "So anjali took a selfie in the usa ");
}
TEST_F(Live, SoakMatchesTheSimulatorExactly) {
    static Harness sim;
    const std::vector<std::string> words = {"teh", "recieve", "hello", "world", "definately", "because", "becuase", "tommorow",
        "meeting", "with", "alot", "people", "peopel", "their", "thier", "question", "monday", "NASA", "dont", "wierd", "adress", "the"};
    for (int round = 0; round < 3; ++round) {
        Rng r{0xABCDEF1234567ULL * static_cast<uint64_t>(round + 1)};
        std::string script;
        for (int i = 0; i < 45; ++i) {
            script += words[r.below(words.size())];
            switch (r.below(10)) {
                case 0: script += ". "; break;
                case 1: script += "? "; break;
                case 2: script += " \b "; break;
                case 3: script += " \b\b\bxyz "; break;
                default: script += " "; break;
            }
        }
        sim.docs.assign(1, FakeDoc{});
        sim.engine.requestClear();
        sim.focus(0);
        sim.type(std::wstring(script.begin(), script.end()));
        ask("set|1|");
        rt->engine().requestClear();
        focus(kTextView);
        delayMs = 15; // about 800 words a minute; any faster and a slow Mac rightly leaves words alone
        type(script);
        EXPECT_EQ(textOf(kTextView), std::string(sim.text().begin(), sim.text().end())) << "round " << round;
    }
}

// ----- how much of a fix is visible -------------------------------------------------------------------------------

TEST_F(Live, FlickerInANativeTextView) {
    ask("flicker|1");
    focus(kTextView);
    delayMs = 40;
    for (int i = 0; i < 3; ++i) type(kFlickerTyped);
    usleep(300000);
    std::cout << "[ flicker ] native text view   " << ask("flicker|1") << "\n";
    EXPECT_EQ(textOf(kTextView).substr(0, std::string(kFlickerFixed).size()), kFlickerFixed);
}

struct Browser : Live {
    static std::string frontTitle(pid_t pid) {
        std::string out;
        AXUIElementRef app = AXUIElementCreateApplication(pid);
        AXUIElementSetMessagingTimeout(app, 1.0f);
        CFTypeRef window = nullptr, title = nullptr;
        if (AXUIElementCopyAttributeValue(app, kAXFocusedWindowAttribute, &window) == kAXErrorSuccess && window) {
            if (AXUIElementCopyAttributeValue(static_cast<AXUIElementRef>(window), kAXTitleAttribute, &title) == kAXErrorSuccess && title) {
                out = [(__bridge NSString*)title UTF8String];
                CFRelease(title);
            }
            CFRelease(window);
        }
        CFRelease(app);
        return out;
    }
    static void measure(int busyMs) {
        NSString* chrome = @"/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";
        if (![NSFileManager.defaultManager isExecutableFileAtPath:chrome]) GTEST_SKIP() << "Chrome is not installed";
        const std::string name = "flicker" + std::to_string(busyMs);
        writeFlickerPage(name + ".html", busyMs);
        NSString* dir = NSFileManager.defaultManager.currentDirectoryPath;
        NSTask* browser = [NSTask new];
        browser.executableURL = [NSURL fileURLWithPath:chrome];
        browser.arguments = @[@"--no-first-run", @"--no-default-browser-check", @"--use-mock-keychain", @"--disable-sync",
            [NSString stringWithFormat:@"--user-data-dir=%@/profile-%s", dir, name.c_str()],
            [NSString stringWithFormat:@"--app=file://%@/%s.html", dir, name.c_str()]];
        browser.standardError = NSFileHandle.fileHandleWithNullDevice;
        ASSERT_TRUE([browser launchAndReturnError:nil]);
        const pid_t pid = browser.processIdentifier;
        for (int i = 0; i < 150 && frontTitle(pid).find("fix:0") == std::string::npos; ++i) usleep(100000);
        EXPECT_NE(frontTitle(pid).find("fix:0"), std::string::npos) << "the page never loaded: " << frontTitle(pid);
        [[NSRunningApplication runningApplicationWithProcessIdentifier:pid] activateWithOptions:NSApplicationActivateAllWindows];
        usleep(1500000);
        rt->engine().requestClear();
        rt->engine().notifyCaretJump(CaretJump::Focus);
        usleep(300000);
        delayMs = 40 + busyMs;
        for (int i = 0; i < 3; ++i) type(kFlickerTyped);
        usleep(1000000);
        const std::string report = frontTitle(pid);
        std::cout << "[ flicker ] Chrome, busy " << busyMs << " ms   " << report << "\n";
        EXPECT_NE(report.find("fix:"), std::string::npos);
        EXPECT_EQ(report.find("fix:0 "), std::string::npos) << "nothing was corrected";
        EXPECT_NE(report.find("text:right"), std::string::npos) << report;
        [browser terminate];
        [browser waitUntilExit];
        usleep(500000);
    }
};
TEST_F(Browser, FlickerInALightPage) { measure(0); }
TEST_F(Browser, FlickerInAHeavyPage) { measure(5); }

// ----- real applications ------------------------------------------------------------------------------------------

struct RealApps : Live {
    static std::string focusedText(pid_t pid) {
        std::string out = "<nothing focused>";
        AXUIElementRef app = AXUIElementCreateApplication(pid);
        AXUIElementSetMessagingTimeout(app, 1.0f);
        CFTypeRef el = nullptr, value = nullptr;
        if (AXUIElementCopyAttributeValue(app, kAXFocusedUIElementAttribute, &el) == kAXErrorSuccess && el) {
            if (AXUIElementCopyAttributeValue(static_cast<AXUIElementRef>(el), kAXValueAttribute, &value) == kAXErrorSuccess && value) {
                id v = CFBridgingRelease(value);
                if ([v isKindOfClass:NSString.class]) out = [v UTF8String];
            }
            CFRelease(el);
        }
        CFRelease(app);
        return out;
    }
    static void exercise(NSString* bundleId, const std::string& file) {
        NSURL* app = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:bundleId];
        if (!app) GTEST_SKIP() << "not installed";
        NSString* path = [NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@(file.c_str())];
        NSTask* open = [NSTask launchedTaskWithExecutableURL:[NSURL fileURLWithPath:@"/usr/bin/open"]
                                                   arguments:@[@"-b", bundleId, path] error:nil terminationHandler:nil];
        [open waitUntilExit];
        NSRunningApplication* running = nil;
        for (int i = 0; i < 100; ++i) {
            running = [NSRunningApplication runningApplicationsWithBundleIdentifier:bundleId].firstObject;
            if (running.active && focusedText(running.processIdentifier) != "<nothing focused>") break;
            usleep(200000);
        }
        if (!running.active) GTEST_SKIP() << "never came to the front";
        usleep(1500000);
        rt->engine().requestClear();
        rt->engine().notifyCaretJump(CaretJump::Focus);
        usleep(400000);
        delayMs = 40;
        type("I saw teh cat and recieved it. ok teh ");
        type("\b");
        usleep(500000);
        EXPECT_EQ(focusedText(running.processIdentifier), "I saw the cat and received it. Ok teh");
        [running forceTerminate];
        usleep(500000);
    }
};
TEST_F(RealApps, TextEdit) {
    std::ofstream("textedit.txt") << "";
    exercise(@"com.apple.TextEdit", "textedit.txt");
}
TEST_F(RealApps, Safari) {
    std::ofstream("safari.html") << "<!doctype html><title>t</title><textarea autofocus autocorrect=off spellcheck=false rows=8 cols=60></textarea>";
    exercise(@"com.apple.Safari", "safari.html");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--target") return runTarget();
    if (!std::getenv("CI")) {
        std::cerr << "live_typing takes over the keyboard and types into the front window. It only runs in CI.\n";
        return 0;
    }
    ::testing::InitGoogleTest(&argc, argv);
    [NSApplication sharedApplication].activationPolicy = NSApplicationActivationPolicyAccessory;
    std::thread([] {
        usleep(300000);
        const int rc = RUN_ALL_TESTS();
        [Live::task terminate];
        std::fflush(nullptr);
        _exit(rc);
    }).detach();
    [NSApp run]; // app-switch notifications arrive on the main run loop, as in the real app
    return 0;
}
