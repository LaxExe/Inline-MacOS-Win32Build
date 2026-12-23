// End to end: a separate process owns real text boxes, keys go through the real Windows input queue, and the
// complete Inline runtime (hook, field detection, engine, SendInput) runs exactly as it does in the app.
#include <gtest/gtest.h>
#include "platform/win/app/win_runtime.h"
#include "tests/unit/engine_harness.h"
#include "platform/win/focus/uia_text.h"
#include <fstream>
#include <iostream>
#include <richedit.h>

namespace {

constexpr wchar_t kTargetClass[] = L"InlineE2ETarget";
constexpr UINT kMsgFocus = WM_APP + 10; // wParam = field index
enum Field { kEdit = 0, kRich = 1, kPassword = 2, kMultiline = 3, kFieldCount = 4 };

// ----- target process ---------------------------------------------------------------------------------------

LRESULT CALLBACK targetProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kMsgFocus) {
        SetForegroundWindow(w);
        SetFocus(GetDlgItem(w, 100 + static_cast<int>(wp)));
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

struct RealApps : E2E {
    PROCESS_INFORMATION app = {};
    void launch(std::wstring cmd, const std::string& exe) {
        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &app)) GTEST_SKIP() << "not installed";
        for (int i = 0; i < 400; ++i) {
            Sleep(50);
            if (identifyWindow(GetForegroundWindow()).exe == exe) break;
        }
        if (identifyWindow(GetForegroundWindow()).exe != exe) GTEST_SKIP() << exe << " never came to the front";
        Sleep(2500);
    }
    void TearDown() override {
        if (!app.hProcess) return;
        TerminateProcess(app.hProcess, 0);
        CloseHandle(app.hProcess);
        CloseHandle(app.hThread);
    }
    void exercise() {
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
    type(L"NASA TEH ");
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
    EXPECT_EQ(textOf(kPassword), L"teh recieve ");
    if (rt) EXPECT_TRUE(rt->engine().trackedTextForTest().empty());
}
TEST_F(E2E, TypingIntoAPasswordBoxTheInstantItGetsFocus) {
    focus(kEdit);
    type(L"hello ");
    SendMessageW(target, kMsgFocus, kPassword, 0);
    delayMs = 0;
    type(L"teh recieve teh ");
    EXPECT_EQ(textOf(kPassword), L"teh recieve teh ");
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
    EXPECT_EQ(s.injectFailures, 0u);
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
TEST_F(RealApps, Notepad) {
    launch(L"notepad.exe", "notepad.exe");
    if (!IsSkipped()) exercise();
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--target") return runTarget();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
