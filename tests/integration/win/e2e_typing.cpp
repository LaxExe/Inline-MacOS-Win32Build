// End to end: a separate process owns real text boxes, keys go through the real Windows input queue, and the
// complete Inline runtime (hook, field detection, engine, SendInput) runs exactly as it does in the app.
#include <gtest/gtest.h>
#include "platform/win/app/win_runtime.h"
#include "tests/integration/flicker_page.h"
#include "tests/unit/engine_harness.h"
#include "core/text/utf.h"
#include "platform/win/focus/uia_text.h"
#include <fstream>
#include <iostream>
#include <richedit.h>

namespace {

constexpr wchar_t kTargetClass[] = L"InlineE2ETarget";
constexpr UINT kMsgFocus = WM_APP + 10; // wParam = field index
constexpr UINT kMsgReveal = WM_APP + 11; // copy a field into the window title; Windows hides passwords from other processes
constexpr UINT kMsgFlicker = WM_APP + 12; // put how visible recent fixes were into the window title, and start over
enum Field { kEdit = 0, kRich = 1, kPassword = 2, kMultiline = 3, kFieldCount = 4 };

// ----- target process ---------------------------------------------------------------------------------------

// How long a fix was visibly unfinished: from its first deletion until the text ends in a space again.
struct FixTimer {
    bool fixing = false;
    int lastLength = 0, fixes = 0;
    LONGLONG start = 0, total = 0, worst = 0;

    static LONGLONG nowUs() {
        LARGE_INTEGER t, f;
        QueryPerformanceCounter(&t);
        QueryPerformanceFrequency(&f);
        return t.QuadPart * 1000000 / f.QuadPart;
    }
    void changed(HWND box) {
        wchar_t text[4096] = {};
        const int n = GetWindowTextW(box, text, 4096);
        if (!fixing && n < lastLength) {
            fixing = true;
            start = nowUs();
        } else if (fixing && n > 0 && text[n - 1] == L' ') {
            fixing = false;
            ++fixes;
            total += nowUs() - start;
            worst = std::max(worst, nowUs() - start);
        }
        lastLength = n;
    }
};

LRESULT CALLBACK targetProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    static FixTimer timer;
    if (msg == WM_COMMAND && HIWORD(wp) == EN_CHANGE) {
        timer.changed(reinterpret_cast<HWND>(lp));
        return 0;
    }
    if (msg == kMsgFlicker) {
        wchar_t report[128];
        swprintf(report, 128, L"fix:%d avg:%lld max:%lld;", timer.fixes, timer.total / std::max(1, timer.fixes), timer.worst);
        SetWindowTextW(w, report);
        timer = {};
        return 1;
    }
    if (msg == kMsgFocus) {
        SetForegroundWindow(w);
        SetFocus(GetDlgItem(w, 100 + static_cast<int>(wp)));
        return 1;
    }
    if (msg == kMsgReveal) {
        wchar_t text[2048] = {};
        GetWindowTextW(GetDlgItem(w, 100 + static_cast<int>(wp)), text, 2048);
        SetWindowTextW(w, text);
        return 1;
    }
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(w, msg, wp, lp);
}

int runTarget() {
    LoadLibraryW(L"Msftedit.dll");
    WNDCLASSW wc = {};
    wc.lpfnWndProc = targetProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kTargetClass;
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, kTargetClass, L"Inline E2E target", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 60,
                             900, 520, nullptr, nullptr, wc.hInstance, nullptr);
    const DWORD base = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP;
    auto child = [&](int i, const wchar_t* cls, DWORD style, int y, int h) {
        HWND c = CreateWindowExW(0, cls, L"", base | style, 10, y, 860, h, w,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(100 + i)), wc.hInstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        SendMessageW(c, EM_SETLIMITTEXT, 200000, 0);
    };
    child(kEdit, L"EDIT", ES_AUTOHSCROLL, 10, 26);
    child(kRich, L"RICHEDIT50W", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, 50, 160);
    SendMessageW(GetDlgItem(w, 100 + kRich), EM_SETEVENTMASK, 0, ENM_CHANGE);
    child(kPassword, L"EDIT", ES_PASSWORD | ES_AUTOHSCROLL, 220, 26);
    child(kMultiline, L"EDIT", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL, 260, 200);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}

// ----- test process -----------------------------------------------------------------------------------------

struct E2E : ::testing::Test {
    static inline WinRuntime* rt = nullptr;
    static inline HWND target = nullptr;
    static inline PROCESS_INFORMATION proc = {};
    static inline int delayMs = 4;
    static inline bool external = false; // the installed Inline.exe does the correcting

    static void SetUpTestSuite() {
        wchar_t self[1024];
        GetModuleFileNameW(nullptr, self, 1024);
        std::wstring cmd = L"\"" + std::wstring(self) + L"\" --target";
        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        ASSERT_TRUE(CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &proc));
        AllowSetForegroundWindow(proc.dwProcessId);
        for (int i = 0; i < 200 && !(target = FindWindowW(kTargetClass, nullptr)); ++i) Sleep(25);
        ASSERT_TRUE(target);

        external = GetEnvironmentVariableW(L"INLINE_E2E_EXTERNAL", nullptr, 0) > 0;
        if (external) return;
        rt = new WinRuntime();
        ASSERT_TRUE(rt->engine().loadDictionaries("dictionaries/frequency_dictionary_en_82_765.txt",
                                                  "dictionaries/frequency_bigramdictionary_en_243_342.txt"));
        ASSERT_TRUE(rt->start()) << "SetWindowsHookEx failed";
    }
    static void TearDownTestSuite() {
        delete rt;
        rt = nullptr;
        if (target) PostMessageW(target, WM_CLOSE, 0, 0);
        if (proc.hProcess && WaitForSingleObject(proc.hProcess, 3000) != WAIT_OBJECT_0) TerminateProcess(proc.hProcess, 1);
        CloseHandle(proc.hProcess);
        CloseHandle(proc.hThread);
    }
    void SetUp() override {
        delayMs = 4;
        if (rt) {
            rt->engine().setConfig(AppConfig{});
            rt->engine().requestClear();
        }
        for (int i = 0; i < kFieldCount; ++i) SendMessageW(box(i), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L""));
    }

    static HWND box(int i) { return GetDlgItem(target, 100 + i); }

    static void focus(int field, bool expectSafe = true) {
        if (!rt) { // arrive from another box, as a person would, since the test just emptied this one
            SendMessageW(target, kMsgFocus, static_cast<WPARAM>(field == kMultiline ? kEdit : kMultiline), 0);
            Sleep(150);
        }
        for (int i = 0; i < 40; ++i) {
            SendMessageW(target, kMsgFocus, static_cast<WPARAM>(field), 0);
            if (GetForegroundWindow() == target) break;
            click(target, 450, 8); // a real click on the title bar always earns foreground
            Sleep(50);
        }
        ASSERT_EQ(GetForegroundWindow(), target) << "no interactive desktop";
        if (rt) rt->engine().notifyCaretJump(CaretJump::Focus);
        if (expectSafe) waitSafe();
    }
    static void waitSafe() {
        if (!rt) { Sleep(400); return; }
        const ULONGLONG until = GetTickCount64() + 3000;
        while (rt->field().fieldSafety() != FieldSafety::Safe && GetTickCount64() < until) Sleep(2);
        ASSERT_EQ(rt->field().fieldSafety(), FieldSafety::Safe) << rt->field().describeForTest();
        Sleep(90); // both looks at the field are done
    }

    static void key(WORD vk, bool down, DWORD extra = 0) {
        INPUT in = {};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = vk;
        in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | extra;
        SendInput(1, &in, sizeof(in));
    }
    static void tap(WORD vk, DWORD extra = 0) {
        key(vk, true, extra);
        key(vk, false, extra);
        if (delayMs) Sleep(static_cast<DWORD>(delayMs));
    }
    static void type(const std::wstring& s) {
        for (wchar_t c : s) {
            if (c == L'\b') { tap(VK_BACK); continue; }
            if (c == L'\n') { tap(VK_RETURN); continue; }
            const SHORT k = VkKeyScanW(c);
            const bool shift = (HIBYTE(k) & 1) != 0;
            if (shift) key(VK_LSHIFT, true);
            tap(LOBYTE(k));
            if (shift) key(VK_LSHIFT, false);
        }
    }
    static void click(HWND w, int x, int y) {
        POINT p{x, y};
        if (w != target) ClientToScreen(w, &p);
        else { RECT r; GetWindowRect(w, &r); p = {r.left + x, r.top + y}; }
        SetCursorPos(p.x, p.y);
        INPUT in[2] = {};
        in[0].type = in[1].type = INPUT_MOUSE;
        in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        SendInput(2, in, sizeof(INPUT));
        Sleep(30);
    }
    static std::wstring passwordText() {
        Sleep(200);
        SendMessageW(target, kMsgReveal, kPassword, 0);
        wchar_t title[2048] = {};
        GetWindowTextW(target, title, 2048);
        return title;
    }
    static std::wstring textOf(int field) {
        std::wstring last;
        for (int stable = 0, i = 0; stable < 4 && i < 200; ++i) {
            Sleep(15);
            const auto n = static_cast<size_t>(SendMessageW(box(field), WM_GETTEXTLENGTH, 0, 0));
            std::wstring now(n + 1, L'\0');
            now.resize(static_cast<size_t>(SendMessageW(box(field), WM_GETTEXT, n + 1, reinterpret_cast<LPARAM>(now.data()))));
            stable = now == last ? stable + 1 : 0;
            last = now;
        }
        return last;
    }
};

// ----- real applications ------------------------------------------------------------------------------------

// Text of whatever control has focus, read the way a screen reader would.
std::wstring focusedText() {
    std::wstring text;
    std::thread([&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            UiaSession uia;
            uia.open(1000);
            if (auto el = uia.focusedElement()) {
                ComPtr<IUIAutomationTextPattern> tp;
                ComPtr<IUIAutomationTextRange> all;
                el->GetCurrentPatternAs(UIA_TextPatternId, __uuidof(IUIAutomationTextPattern), tp.putVoid());
                if (tp && SUCCEEDED(tp->get_DocumentRange(all.put()))) text = rangeText(all.get(), 4000);
            }
        }
        CoUninitialize();
    }).join();
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n')) text.pop_back();
    return text;
}

// True once the app's text box, not just its window, has keyboard focus. Slow machines can take many seconds.
bool textBoxHasFocus() {
    bool ready = false;
    std::thread([&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            UiaSession uia;
            uia.open(1000);
            CONTROLTYPEID type = 0;
            if (auto el = uia.focusedElement()) el->get_CachedControlType(&type);
            ready = type == UIA_EditControlTypeId || type == UIA_DocumentControlTypeId;
        }
        CoUninitialize();
    }).join();
    return ready;
}

struct RealApps : E2E {
    PROCESS_INFORMATION app = {};
    void launch(std::wstring cmd, const std::string& exe, DWORD settleMs = 2500) {
        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &app)) GTEST_SKIP() << "not installed";
        for (int i = 0; i < 400; ++i) {
            Sleep(50);
            if (identifyWindow(GetForegroundWindow()).exe == exe) break;
        }
        if (identifyWindow(GetForegroundWindow()).exe != exe) GTEST_SKIP() << exe << " never came to the front";
        Sleep(settleMs);
    }
    void TearDown() override {
        if (!app.hProcess) return;
        TerminateProcess(app.hProcess, 0);
        CloseHandle(app.hProcess);
        CloseHandle(app.hThread);
    }
    void exercise() {
        for (int i = 0; i < 100 && !textBoxHasFocus(); ++i) Sleep(200);
        ASSERT_TRUE(textBoxHasFocus()) << "the app never became ready to type into";
        Sleep(500);
        if (rt) waitSafe();
        type(L"I saw teh cat and recieved it. ok");
        Sleep(400);
        EXPECT_EQ(focusedText(), L"I saw the cat and received it. ok");
        type(L" teh ");
        tap(VK_BACK);
        Sleep(400);
        EXPECT_EQ(focusedText(), L"I saw the cat and received it. Ok teh");
        for (int i = 0; i < 2; ++i) tap(VK_LEFT, KEYEVENTF_EXTENDEDKEY); // caret inside "teh"
        if (rt) waitSafe();
        type(L"r ");
        Sleep(400);
        EXPECT_EQ(focusedText(), L"I saw the cat and received it. Ok tr eh");
    }
};

std::string diagnosis() {
    if (!E2E::rt) return {};
    const auto s = E2E::rt->engine().stats();
    return "corrections=" + std::to_string(s.corrections) + " leftAlone=" + std::to_string(s.skippedUnsafe) + " refused=" +
           std::to_string(s.injectFailures) + "\n  field: " + E2E::rt->field().describeForTest();
}

struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    size_t below(size_t n) { return static_cast<size_t>(next() % n); }
};

} // namespace

TEST_F(E2E, CorrectsInEveryKindOfTextBox) {
    for (int field : {kEdit, kRich, kMultiline}) {
        focus(field);
        type(L"I saw teh cat and recieved it. ");
        EXPECT_EQ(textOf(field), L"I saw the cat and received it. ") << "field " << field;
    }
}
TEST_F(E2E, PunctuationTypedWithShiftHeld) {
    focus(kEdit);
    type(L"is it teh? no! teh: ");
    EXPECT_EQ(textOf(kEdit), L"Is it the? No! The: ");
    EXPECT_FALSE(GetAsyncKeyState(VK_SHIFT) & 0x8000) << "Shift left stuck down";
}
TEST_F(E2E, RightShiftIsHandledToo) {
    focus(kEdit);
    type(L"so teh");
    key(VK_RSHIFT, true, KEYEVENTF_EXTENDEDKEY);
    tap(VK_OEM_2);
    EXPECT_TRUE(GetAsyncKeyState(VK_SHIFT) & 0x8000) << "the user is still holding Shift";
    tap('A');
    key(VK_RSHIFT, false, KEYEVENTF_EXTENDEDKEY);
    EXPECT_EQ(textOf(kEdit), L"So the?A");
    EXPECT_FALSE(GetAsyncKeyState(VK_SHIFT) & 0x8000);
}
TEST_F(E2E, CapsLockTypingIsUnderstood) {
    focus(kEdit);
    tap(VK_CAPITAL);
    type(L"nasa teh "); // Caps Lock on, no Shift
    tap(VK_CAPITAL);
    EXPECT_EQ(textOf(kEdit), L"NASA THE ");
}
TEST_F(E2E, BackspaceUndoes) {
    focus(kRich);
    type(L"I saw teh ");
    EXPECT_EQ(textOf(kRich), L"I saw the ");
    tap(VK_BACK);
    EXPECT_EQ(textOf(kRich), L"I saw teh");
    type(L" ok");
    EXPECT_EQ(textOf(kRich), L"I saw teh ok");
}
TEST_F(E2E, AnAppsOwnUndoStillWorksAfterAFix) {
    for (int field : {kEdit, kRich, kMultiline}) {
        focus(field);
        type(L"I saw teh ");
        ASSERT_EQ(textOf(field), L"I saw the ");
        SendMessageW(box(field), EM_UNDO, 0, 0);
        const std::wstring undone = textOf(field);
        EXPECT_NE(undone, L"I saw the ") << "field " << field;
        EXPECT_EQ(std::wstring(L"I saw the I saw teh ").find(undone.substr(0, 5)), 0u) << wideToUtf8(undone);
    }
}
TEST_F(E2E, TheSameMistakeTwiceInABurst) {
    for (int field : {kEdit, kRich}) {
        for (int round = 0; round < 6; ++round) {
            SendMessageW(box(field), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L""));
            if (rt) rt->engine().requestClear();
            focus(field);
            delayMs = 0;
            type(L"so becuase. becuase becuase teh teh, teh end ");
            EXPECT_EQ(textOf(field), L"So because. Because because the the, the end ") << "field " << field;
            if (!rt) break;
        }
    }
}
TEST_F(E2E, NeverEditsAroundTextTheBoxFilledInItself) {
    if (!rt) GTEST_SKIP();
    for (int field : {kEdit, kRich}) {
        focus(field);
        type(L"so teh");
        SendMessageW(box(field), EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"ory")); // autocomplete: "so teh[ory]"
        SendMessageW(box(field), EM_SETSEL, 6, 9);
        type(L" ");
        EXPECT_EQ(textOf(field), L"So teh ") << "field " << field;
    }
}
TEST_F(E2E, FixesInsideAParagraphLeaveTheRestAlone) {
    if (!rt) GTEST_SKIP(); // the text is planted without the installed app being able to notice
    for (int field : {kEdit, kRich, kMultiline}) {
        focus(field);
        SendMessageW(box(field), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"first  last"));
        SendMessageW(box(field), EM_SETSEL, 6, 6);
        if (rt) rt->engine().notifyCaretJump(CaretJump::Click);
        waitSafe();
        type(L"recieve ");
        EXPECT_EQ(textOf(field), L"first receive  last") << "field " << field;
    }
}
TEST_F(E2E, EnterNeverCorrects) {
    focus(kMultiline);
    type(L"I saw teh\nand teh ");
    EXPECT_EQ(textOf(kMultiline), L"I saw teh\r\nAnd the ");
}
TEST_F(E2E, PasswordsAreNeverTouched) {
    focus(kPassword, false);
    Sleep(300);
    if (rt) EXPECT_EQ(rt->field().fieldSafety(), FieldSafety::Secure);
    type(L"teh recieve ");
    EXPECT_EQ(passwordText(), L"teh recieve ");
    if (rt) EXPECT_TRUE(rt->engine().trackedTextForTest().empty());
}
TEST_F(E2E, TypingIntoAPasswordBoxTheInstantItGetsFocus) {
    focus(kEdit);
    type(L"hello ");
    SendMessageW(target, kMsgFocus, kPassword, 0);
    delayMs = 0;
    type(L"teh recieve teh ");
    EXPECT_EQ(passwordText(), L"teh recieve teh ");
}
TEST_F(E2E, ClickingIntoAWordNeverCorruptsIt) {
    focus(kRich);
    SendMessageW(box(kRich), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"my wo"));
    RECT r;
    GetClientRect(box(kRich), &r);
    click(box(kRich), r.right - 40, 8); // right of the text: caret lands at the end of the line
    waitSafe();
    type(L"rld and teh ");
    EXPECT_EQ(textOf(kRich), L"my world and the ");
}
TEST_F(E2E, ArrowKeysIntoAWordNeverCorruptIt) {
    focus(kEdit);
    type(L"see tomow");
    tap(VK_LEFT, KEYEVENTF_EXTENDEDKEY);
    waitSafe();
    type(L"rro");
    tap(VK_END, KEYEVENTF_EXTENDEDKEY);
    waitSafe();
    type(L" teh ");
    EXPECT_EQ(textOf(kEdit), L"See tomorrow the ");
}
TEST_F(E2E, ClickAfterASpaceCorrectsTheVeryFirstWord) {
    focus(kRich);
    SendMessageW(box(kRich), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"I saw "));
    RECT r;
    GetClientRect(box(kRich), &r);
    click(box(kRich), r.right - 40, 8);
    waitSafe();
    type(L"teh ");
    EXPECT_EQ(textOf(kRich), L"I saw the ");
}
TEST_F(E2E, SwitchingFieldsMidWord) {
    focus(kEdit);
    type(L"rec");
    focus(kRich);
    type(L"I saw teh ");
    focus(kEdit);
    SendMessageW(box(kEdit), EM_SETSEL, 100, 100);
    waitSafe();
    type(L"eive ");
    EXPECT_EQ(textOf(kRich), L"I saw the ");
    EXPECT_EQ(textOf(kEdit), L"receive ");
}
TEST_F(E2E, ExcludedAppIsLeftAlone) {
    if (!rt) GTEST_SKIP();
    AppConfig cfg;
    cfg.disabledApps = {"e2e_typing.exe"};
    rt->engine().setConfig(cfg);
    focus(kEdit);
    type(L"I saw teh ");
    EXPECT_EQ(textOf(kEdit), L"I saw teh ");
}
TEST_F(E2E, RecoversWhenWindowsDropsTheHook) {
    if (!rt) GTEST_SKIP();
    focus(kEdit);
    rt->hook().removeForTest();
    Sleep(100);
    type(L"I saw teh ");
    EXPECT_EQ(textOf(kEdit), L"I saw teh ");
    rt->hook().reinstall();
    Sleep(100);
    waitSafe();
    type(L"and teh ");
    EXPECT_EQ(textOf(kEdit), L"I saw teh and the ");
}
TEST_F(E2E, GlobalShortcutFiresAndDoesNotCountAsTyping) {
    if (!rt) GTEST_SKIP();
    std::atomic<int> fired{0};
    const uint32_t id = rt->registerHotkey(KeyCode::K, Mod::Cmd | Mod::Option | Mod::Shift, [&] { ++fired; });
    ASSERT_NE(id, 0u);
    focus(kEdit);
    type(L"I saw teh ");
    for (WORD m : {VK_LCONTROL, VK_LMENU, VK_LSHIFT}) key(m, true);
    tap('K');
    for (WORD m : {VK_LSHIFT, VK_LMENU, VK_LCONTROL}) key(m, false);
    for (int i = 0; i < 50 && !fired; ++i) Sleep(10);
    EXPECT_EQ(fired, 1);
    EXPECT_TRUE(rt->engine().lastCorrection().canUndo);
    rt->unregisterHotkey(id);
}
TEST_F(E2E, SelectedTextCanBeReadAndReplaced) {
    if (!rt) GTEST_SKIP();
    AppConfig cfg;
    cfg.ignoreWords = {"zorbix"};
    rt->engine().setConfig(cfg);
    focus(kRich);
    type(L"ask zorbix now ");
    SendMessageW(box(kRich), EM_SETSEL, 4, 10);
    Sleep(50);
    std::string selected;
    std::thread([&] { selected = rt->selectedText(); }).join();
    EXPECT_EQ(selected, "zorbix");
    EXPECT_TRUE(rt->replaceSelection("Zorbix"));
    EXPECT_EQ(textOf(kRich), L"Ask Zorbix now ");
}

// Types a long messy passage at machine speed and compares with the simulated editor, character for character.
TEST_F(E2E, SoakMatchesTheSimulatorExactly) {
    static Harness sim;
    const std::vector<std::wstring> words = {L"teh", L"recieve", L"hello", L"world", L"definately", L"because", L"becuase",
        L"tommorow", L"meeting", L"with", L"alot", L"whenI", L"people", L"peopel", L"their", L"thier", L"question",
        L"monday", L"useState", L"NASA", L"dont", L"cant", L"wierd", L"adress", L"seperate", L"the", L"and", L"for"};
    for (int round = 0; round < 6; ++round) {
        Rng r{0xABCDEF1234567ULL * static_cast<uint64_t>(round + 1)};
        std::wstring script;
        for (int i = 0; i < 90; ++i) {
            script += words[r.below(words.size())];
            switch (r.below(12)) {
                case 0: script += L". "; break;
                case 1: script += L"? "; break;
                case 2: script += L", "; break;
                case 3: script += L" \b "; break;
                case 4: script += L" \b\b\bxyz "; break;
                default: script += L" "; break;
            }
        }
        sim.docs.assign(1, FakeDoc{});
        sim.engine.requestClear();
        sim.focus(0);
        sim.type(script);

        const int field = round % 2 ? kRich : kEdit;
        delayMs = round < 4 ? 0 : 2;
        SendMessageW(box(field), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L""));
        if (rt) rt->engine().requestClear(); // forget words rejected in earlier rounds, as the simulator does
        else if (round > 0) break;
        focus(field);
        type(script);
        EXPECT_EQ(textOf(field), sim.text()) << "round " << round;
    }
}

TEST_F(E2E, HookStaysFarInsideTheTimeLimit) {
    if (!rt) GTEST_SKIP();
    const auto s = rt->engine().stats();
    std::cout << "[ e2e ] corrections=" << s.corrections << " undos=" << s.undos << " leftAlone=" << s.skippedUnsafe
              << " refused=" << s.injectFailures << " hookEvents=" << rt->hook().eventCount()
              << " worstCallback=" << rt->hook().worstCallbackUs() << "us recoveries=" << rt->monitor().hookRecoveries() << "\n";
    EXPECT_LT(rt->hook().worstCallbackUs(), 150000);
    EXPECT_LE(s.injectFailures, 2u) << "only NeverEditsAroundTextTheBoxFilledInItself should be refused";
}

// ----- ghost text -------------------------------------------------------------------------------------------

struct Ghost : E2E {
    void SetUp() override {
        E2E::SetUp();
        if (!rt) GTEST_SKIP();
        AppConfig cfg;
        cfg.ghostTextEnabled = true;
        cfg.smartPredictionsEnabled = false; // the instant n-gram layer gives the same answer every time
        rt->engine().setConfig(cfg);
    }
    static bool waitVisible(bool want, int ms = 1500) {
        for (int i = 0; i < ms / 10; ++i) {
            if (rt->overlay().visibleForTest() == want) return true;
            Sleep(10);
        }
        return false;
    }
};

TEST_F(Ghost, AppearsBesideTheCaretAndTabAccepts) {
    for (int field : {kRich, kMultiline}) {
        rt->engine().requestClear(); // a suggestion rejected in one box is not offered again
        focus(field);
        type(L"thank you for ");
        ASSERT_TRUE(waitVisible(true)) << "field " << field;
        const std::wstring ghost = rt->engine().visibleGhostForTest();
        ASSERT_FALSE(ghost.empty());
        std::wcout << L"[ ghost ] suggested: " << ghost << L"\n";

        RECT g, f;
        GetWindowRect(rt->overlay().windowForTest(), &g);
        GetWindowRect(box(field), &f);
        EXPECT_GE(g.left, f.left);
        EXPECT_LE(g.top, f.top + 40) << "should sit on the first line";
        EXPECT_GE(g.bottom, f.top);
        EXPECT_EQ(GetForegroundWindow(), target) << "the overlay must never take focus";

        const std::wstring before = textOf(field);
        ASSERT_EQ(rt->engine().visibleGhostForTest(), ghost);
        tap(VK_TAB);
        EXPECT_EQ(textOf(field), before + ghost);
        tap(VK_BACK);
        EXPECT_EQ(textOf(field), before) << "one Backspace takes the whole suggestion back";
    }
}
TEST_F(Ghost, TypingThroughTheSuggestionKeepsItInStep) {
    focus(kRich);
    type(L"thank you for ");
    ASSERT_TRUE(waitVisible(true));
    const std::wstring ghost = rt->engine().visibleGhostForTest();
    ASSERT_GE(ghost.size(), 3u);
    type(ghost.substr(0, 2));
    Sleep(150);
    EXPECT_EQ(rt->engine().visibleGhostForTest().substr(0, 1), ghost.substr(2, 1));
}
TEST_F(Ghost, DisappearsOnClickEscapeAndMismatch) {
    focus(kRich);
    type(L"thank you for ");
    ASSERT_TRUE(waitVisible(true));
    tap(VK_ESCAPE);
    EXPECT_TRUE(waitVisible(false));
    type(L"it thank you for ");
    if (waitVisible(true)) {
        click(box(kRich), 300, 80);
        EXPECT_TRUE(waitVisible(false));
    }
}
TEST_F(Ghost, TabStaysAnOrdinaryTabWhenNothingIsShown) {
    focus(kRich);
    type(L"zq");
    Sleep(200);
    if (rt->overlay().visibleForTest()) GTEST_SKIP();
    tap(VK_TAB);
    EXPECT_NE(textOf(kRich).find(L"zq\t"), std::wstring::npos);
}
TEST_F(Ghost, NeverShownInPasswordBoxes) {
    focus(kPassword, false);
    Sleep(300);
    type(L"thank you for ");
    EXPECT_FALSE(waitVisible(true, 600));
    EXPECT_EQ(passwordText(), L"thank you for ");
}
TEST_F(Ghost, AutocorrectIsUnaffected) {
    focus(kRich);
    delayMs = 0;
    type(L"I saw teh cat and recieved it. ");
    const std::string why = diagnosis();
    EXPECT_EQ(textOf(kRich), L"I saw the cat and received it. ") << why;
}
TEST_F(Ghost, LocalModelAnswersAndSurvivesItsProcessDying) {
    if (!rt->predictor().isModelAvailable()) GTEST_SKIP() << "model not bundled in this build";
    const auto first = rt->predictor().predict(1, L"Looking forward to your ", L"", 3);
    std::wcout << L"[ model ] \"" << first.text << L"\" " << first.latencyUs / 1000 << L" ms\n";
    EXPECT_TRUE(rt->predictor().isHelperRunning());
    int64_t worst = 0;
    int answered = 0;
    for (const wchar_t* ctx : {L"Hello, I wanted to follow ", L"Thank you ", L"Can we schedule a ", L"Let me know if you "}) {
        const auto r = rt->predictor().predict(2, ctx, L"", 3);
        std::wcout << L"[ model ] \"" << ctx << L"\" -> \"" << r.text << L"\" " << r.latencyUs / 1000 << L" ms\n";
        answered += r.text.empty() ? 0 : 1;
        worst = std::max(worst, r.latencyUs);
    }
    EXPECT_GE(answered, 3);
    EXPECT_LT(worst, 400000);
    system("taskkill /im InlinePredictor.exe /f >nul 2>nul");
    Sleep(300);
    (void)rt->predictor().predict(3, L"Thank you ", L"", 3);
    EXPECT_FALSE(rt->predictor().isCircuitTripped());
    EXPECT_FALSE(rt->predictor().predict(4, L"Thank you ", L"", 3).text.empty()) << "helper should have restarted";
}

TEST_F(RealApps, Edge) {
    std::ofstream("e2e_page.html") << "<!doctype html><title>e2e</title><textarea autofocus spellcheck=false rows=8 cols=60></textarea>";
    wchar_t cwd[1024];
    GetCurrentDirectoryW(1024, cwd);
    const std::wstring dir = cwd;
    launch(L"\"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe\" --no-first-run --no-default-browser-check "
           L"--disable-sync --user-data-dir=\"" + dir + L"\\edge-profile\" --app=\"file:///" + dir + L"/e2e_page.html\"", "msedge.exe");
    if (!IsSkipped()) exercise();
}
// ----- how much of a fix is visible -------------------------------------------------------------------------

TEST_F(E2E, FlickerInNativeTextBoxes) {
    if (!rt) GTEST_SKIP();
    for (int field : {kEdit, kRich}) {
        focus(field);
        SendMessageW(target, kMsgFlicker, 0, 0);
        delayMs = 40;
        const std::string typed = kFlickerTyped, fixed = kFlickerFixed;
        for (int i = 0; i < 3; ++i) type(std::wstring(typed.begin(), typed.end()));
        EXPECT_EQ(textOf(field).substr(0, fixed.size()), std::wstring(fixed.begin(), fixed.end()));
        SendMessageW(target, kMsgFlicker, 0, 0);
        wchar_t report[256] = {};
        GetWindowTextW(target, report, 256);
        std::cout << "[ flicker ] " << (field == kEdit ? "text box " : "rich text") << "   " << wideToUtf8(report) << "\n";
    }
}

struct BrowserFlicker : RealApps {
    void measure(int busyMs) {
        const std::string name = "flicker" + std::to_string(busyMs);
        writeFlickerPage(name + ".html", busyMs);
        wchar_t cwd[1024];
        GetCurrentDirectoryW(1024, cwd);
        const std::wstring dir = cwd, page(name.begin(), name.end());
        launch(L"\"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe\" --no-first-run --no-default-browser-check "
               L"--disable-sync --user-data-dir=\"" + dir + L"\\profile-" + page + L"\" --app=\"file:///" + dir + L"/" + page + L".html\"",
               "msedge.exe");
        if (IsSkipped() || !rt) return;
        for (int i = 0; i < 100 && !textBoxHasFocus(); ++i) Sleep(200);
        ASSERT_TRUE(textBoxHasFocus());
        Sleep(500);
        waitSafe();
        delayMs = 40 + busyMs;
        const std::string typed = kFlickerTyped;
        for (int i = 0; i < 3; ++i) type(std::wstring(typed.begin(), typed.end()));
        Sleep(1000);
        wchar_t title[512] = {};
        GetWindowTextW(GetForegroundWindow(), title, 512);
        const std::string report = wideToUtf8(title);
        std::cout << "[ flicker ] Edge, busy " << busyMs << " ms   " << report << "\n";
        EXPECT_NE(report.find("fix:"), std::string::npos);
        EXPECT_EQ(report.find("fix:0 "), std::string::npos) << "nothing was corrected";
        EXPECT_NE(report.find("text:right"), std::string::npos) << report;
    }
};
TEST_F(BrowserFlicker, InALightPage) { measure(0); }
TEST_F(BrowserFlicker, InAHeavyPage) { measure(5); }

// The page has just loaded and the browser has not built its accessibility tree yet: the riskiest moment.
TEST_F(RealApps, EdgePasswordBoxOnAFreshPage) {
    std::ofstream("e2e_pw.html") << "<!doctype html><title>start</title><input id=p type=password autofocus>"
                                    "<script>p.oninput=()=>document.title='pw:'+p.value</script>";
    wchar_t cwd[1024];
    GetCurrentDirectoryW(1024, cwd);
    const std::wstring dir = cwd;
    launch(L"\"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe\" --no-first-run --no-default-browser-check "
           L"--disable-sync --user-data-dir=\"" + dir + L"\\edge-profile-pw\" --app=\"file:///" + dir + L"/e2e_pw.html\"", "msedge.exe", 900);
    if (IsSkipped()) return;
    type(L"teh recieve! teh ");
    wchar_t title[512] = {};
    for (int i = 0; i < 40 && std::wstring(title).find(L"pw:teh recieve! teh") == std::wstring::npos; ++i) {
        Sleep(50);
        GetWindowTextW(GetForegroundWindow(), title, 512);
    }
    EXPECT_NE(std::wstring(title).find(L"pw:teh recieve! teh"), std::wstring::npos) << "title: " << wideToUtf8(title);
    if (rt) EXPECT_TRUE(rt->engine().trackedTextForTest().empty());
}
TEST_F(RealApps, Notepad) {
    launch(L"notepad.exe", "notepad.exe");
    if (!IsSkipped()) exercise();
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--target") return runTarget();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
