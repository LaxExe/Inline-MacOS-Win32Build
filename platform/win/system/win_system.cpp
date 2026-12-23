#include "platform/win/system/win_system.h"
#include "core/text/utf.h"
#include "platform/win/focus/foreground_app.h"
#include "platform/win/focus/uia_text.h"
#include "platform/win/win_common.h"
#include <algorithm>
#include <atomic>
#include <cwctype>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <unordered_set>
#include <winver.h>

// ---------------------------------------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------------------------------------

static bool personalizeFlag(const wchar_t* name, bool fallback) {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", name,
                     RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return fallback;
    }
    return value != 0;
}

bool isSystemInDarkMode() { return !personalizeFlag(L"SystemUsesLightTheme", false); }
bool isAppsThemeDark() { return !personalizeFlag(L"AppsUseLightTheme", true); }

void setNativeWindowAppearance(void* hwnd, bool dark) {
    if (!hwnd) return;
    const BOOL on = dark ? TRUE : FALSE;
    constexpr DWORD kUseImmersiveDarkMode = 20;
    DwmSetWindowAttribute(static_cast<HWND>(hwnd), kUseImmersiveDarkMode, &on, sizeof(on));
}

void bringAppToFront() { AllowSetForegroundWindow(GetCurrentProcessId()); }

// ---------------------------------------------------------------------------------------------------------
// Installed apps
// ---------------------------------------------------------------------------------------------------------

static bool isDeveloperExe(const std::string& exe) {
    static const char* kKeys[] = {
        "windowsterminal", "cmd.", "powershell", "pwsh", "conhost", "wezterm", "alacritty", "warp", "mintty", "putty",
        "code.", "code - ", "cursor", "windsurf", "devenv", "idea", "pycharm", "webstorm", "clion", "goland", "rider",
        "phpstorm", "studio64", "sublime_text", "zed.", "notepad++", "vim", "emacs", "postman", "insomnia", "docker",
        "githubdesktop", "sourcetree", "fork.", "tableplus", "dbeaver", "azuredatastudio", "ssms"};
    return std::any_of(std::begin(kKeys), std::end(kKeys), [&](const char* k) { return exe.find(k) != std::string::npos; });
}

static std::wstring fileDescription(const std::wstring& path) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (size == 0) return {};
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};
    struct Lang { WORD lang, codepage; }* langs = nullptr;
    UINT bytes = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&langs), &bytes) || bytes < sizeof(Lang)) return {};
    wchar_t key[80];
    swprintf(key, 80, L"\\StringFileInfo\\%04x%04x\\FileDescription", static_cast<unsigned>(langs[0].lang), static_cast<unsigned>(langs[0].codepage));
    wchar_t* text = nullptr;
    if (!VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&text), &bytes) || !text) return {};
    return text;
}

static std::string lowerAscii(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

static bool describeExe(const std::wstring& path, std::wstring displayName, InstalledAppInfo& out) {
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring file = slash == std::wstring::npos ? path : path.substr(slash + 1);
    if (file.size() < 5 || _wcsicmp(file.c_str() + file.size() - 4, L".exe") != 0) return false;
    // Many shortcuts start a Windows tool with arguments ("Anaconda Prompt" is cmd.exe). Use the tool's own name.
    wchar_t windows[MAX_PATH] = {};
    const UINT len = GetWindowsDirectoryW(windows, MAX_PATH);
    if (len > 0 && _wcsnicmp(path.c_str(), windows, len) == 0) displayName.clear();
    if (displayName.empty()) displayName = fileDescription(path);
    if (displayName.empty()) displayName = file.substr(0, file.size() - 4);
    out.bundleId = lowerAscii(wideToUtf8(file));
    out.displayName = wideToUtf8(displayName);
    out.appPath = wideToUtf8(path);
    out.isDeveloperApp = isDeveloperExe(out.bundleId);
    return true;
}

bool resolveAppBundleInfo(const std::string& exePath, InstalledAppInfo& out) {
    std::wstring path = utf8ToWide(exePath);
    std::replace(path.begin(), path.end(), L'/', L'\\');
    return describeExe(path, L"", out);
}

static std::wstring shortcutTarget(IShellLinkW* link, IPersistFile* file, const std::wstring& lnk) {
    wchar_t target[1024] = {};
    if (FAILED(file->Load(lnk.c_str(), STGM_READ)) || FAILED(link->GetPath(target, 1024, nullptr, 0))) return {};
    return target;
}

template <typename Fn>
static void walkShortcuts(const std::wstring& dir, int depth, Fn&& fn) {
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const std::wstring full = dir + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth > 0) walkShortcuts(full, depth - 1, fn);
        } else if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".lnk") == 0) {
            fn(full, name.substr(0, name.size() - 4));
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

std::vector<InstalledAppInfo> enumerateInstalledApps() {
    std::vector<InstalledAppInfo> apps;
    std::unordered_set<std::string> seen{"inline.exe"};
    auto add = [&](const std::wstring& path, const std::wstring& name) {
        InstalledAppInfo info;
        if (!describeExe(path, name, info)) return;
        const std::string& exe = info.bundleId;
        if (exe.find("unins") == 0 || exe.find("uninstall") != std::string::npos || exe == "msiexec.exe") return;
        if (seen.insert(exe).second) apps.push_back(std::move(info));
    };

    // Apps with a visible window first: useful even when they have no Start menu entry.
    std::vector<std::wstring> running;
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        if (IsWindowVisible(w) && GetWindowTextLengthW(w) > 0 && !GetWindow(w, GW_OWNER)) {
            const AppIdentity id = identifyWindow(w);
            if (!id.path.empty()) reinterpret_cast<std::vector<std::wstring>*>(lp)->push_back(utf8ToWide(id.path));
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&running));
    for (const auto& path : running) add(path, L"");

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> file;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, link.putVoid())) &&
            SUCCEEDED(link->QueryInterface(IID_IPersistFile, file.putVoid()))) {
            for (const KNOWNFOLDERID& folder : {FOLDERID_CommonPrograms, FOLDERID_Programs}) {
                PWSTR dir = nullptr;
                if (SUCCEEDED(SHGetKnownFolderPath(folder, 0, nullptr, &dir))) {
                    walkShortcuts(dir, 2, [&](const std::wstring& lnk, const std::wstring& name) {
                        const std::wstring target = shortcutTarget(link.get(), file.get(), lnk);
                        if (!target.empty()) add(target, name);
                    });
                }
                CoTaskMemFree(dir);
            }
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();

    std::sort(apps.begin(), apps.end(), [](const InstalledAppInfo& a, const InstalledAppInfo& b) {
        return lowerAscii(a.displayName) < lowerAscii(b.displayName);
    });
    return apps;
}

// ---------------------------------------------------------------------------------------------------------
// Start with Windows
// ---------------------------------------------------------------------------------------------------------

static constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr wchar_t kRunValue[] = L"Inline";

static std::wstring startupCommand() {
    wchar_t path[1024];
    const DWORD n = GetModuleFileNameW(nullptr, path, 1024);
    return L"\"" + std::wstring(path, n) + L"\" --background"; // quoted: the user folder may contain spaces
}

bool setLaunchAtLogin(bool enable) {
    if (!enable) {
        const LSTATUS s = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue);
        return s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND;
    }
    const std::wstring cmd = startupCommand();
    return RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, cmd.c_str(),
                           static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool isLaunchAtLoginEnabled() {
    wchar_t value[1200] = {};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS &&
           startupCommand() == value; // an entry for an old install location does not count
}

// ---------------------------------------------------------------------------------------------------------
// Health
// ---------------------------------------------------------------------------------------------------------

static std::atomic<bool> gHookHealthy{false};
void setKeyboardHookHealthy(bool healthy) { gHookHealthy.store(healthy); }
bool checkInputMonitoringPermission() { return gHookHealthy.load(); }

bool checkAccessibilityPermission(bool) {
    static const bool available = RegGetValueW(HKEY_CLASSES_ROOT, L"CLSID\\{e22ad333-b25f-460c-83d0-0581107395c9}\\InprocServer32",
                                               nullptr, RRF_RT_ANY, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    return available;
}

// ---------------------------------------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------------------------------------

static bool anyModifierDown() {
    for (int vk : {VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN}) {
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    }
    return false;
}

bool waitForModifiersReleased(int timeoutMs) {
    for (int waited = 0; anyModifierDown(); waited += 10) {
        if (waited >= timeoutMs) return false;
        Sleep(10);
    }
    return true;
}

static std::wstring readClipboardText() {
    std::wstring text;
    if (!OpenClipboard(nullptr)) return text;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* p = static_cast<const wchar_t*>(GlobalLock(h))) {
            text = p;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return text;
}

// Copies via Ctrl+C only when it can put the clipboard back exactly: it was empty or held plain text. Anything
// richer (images, files, spreadsheet cells) is left alone rather than destroyed.
static std::wstring selectionThroughClipboard() {
    bool hadText = false, onlyText = true;
    if (!OpenClipboard(nullptr)) return {};
    for (UINT f = EnumClipboardFormats(0); f != 0; f = EnumClipboardFormats(f)) {
        const bool texty = f == CF_UNICODETEXT || f == CF_TEXT || f == CF_OEMTEXT || f == CF_LOCALE;
        hadText = hadText || f == CF_UNICODETEXT;
        onlyText = onlyText && texty;
    }
    CloseClipboard();
    if (!onlyText || !waitForModifiersReleased(800)) return {};
    const std::wstring original = hadText ? readClipboardText() : std::wstring();

    const DWORD seq = GetClipboardSequenceNumber();
    INPUT in[4] = {};
    const WORD keys[4] = {VK_CONTROL, 'C', 'C', VK_CONTROL};
    for (int i = 0; i < 4; ++i) {
        in[i].type = INPUT_KEYBOARD;
        in[i].ki.wVk = keys[i];
        in[i].ki.wScan = static_cast<WORD>(MapVirtualKeyW(keys[i], MAPVK_VK_TO_VSC));
        in[i].ki.dwFlags = i >= 2 ? KEYEVENTF_KEYUP : 0;
        in[i].ki.dwExtraInfo = kInlineInputTag;
    }
    SendInput(4, in, sizeof(INPUT));
    for (int i = 0; i < 40 && GetClipboardSequenceNumber() == seq; ++i) Sleep(5);
    if (GetClipboardSequenceNumber() == seq) return {};
    const std::wstring selected = readClipboardText();

    if (OpenClipboard(nullptr)) {
        EmptyClipboard();
        if (hadText) {
            const size_t bytes = (original.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                if (void* p = GlobalLock(mem)) {
                    memcpy(p, original.c_str(), bytes);
                    GlobalUnlock(mem);
                }
                if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
            }
        }
        CloseClipboard();
    }
    return selected;
}

std::string getSelectedTextFromFrontmostApp() {
    std::wstring text;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        UiaSession uia;
        if (uia.open(300)) {
            if (auto el = uia.focusedElement()) {
                BOOL password = TRUE;
                if (FAILED(el->get_CachedIsPassword(&password)) || password) {
                    if (SUCCEEDED(com)) CoUninitialize();
                    return {};
                }
                ComPtr<IUIAutomationTextPattern> pattern;
                el->GetCurrentPatternAs(UIA_TextPatternId, __uuidof(IUIAutomationTextPattern), pattern.putVoid());
                ComPtr<IUIAutomationTextRangeArray> ranges;
                ComPtr<IUIAutomationTextRange> first;
                int n = 0;
                if (pattern && SUCCEEDED(pattern->GetSelection(ranges.put())) && ranges &&
                    SUCCEEDED(ranges->get_Length(&n)) && n > 0 && SUCCEEDED(ranges->GetElement(0, first.put()))) {
                    text = rangeText(first.get(), 200);
                }
            }
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    if (text.empty()) text = selectionThroughClipboard();
    return wideToUtf8(text);
}

// ---------------------------------------------------------------------------------------------------------
// Power
// ---------------------------------------------------------------------------------------------------------

PowerState currentPowerState() {
    SYSTEM_POWER_STATUS s = {};
    if (!GetSystemPowerStatus(&s)) return {};
    return {s.ACLineStatus == 0, s.SystemStatusFlag == 1};
}

bool systemAutocorrectIsOn() {
    DWORD value = 0, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Input\\Settings", L"EnableHwkbAutocorrection2",
                        RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value == 1;
}

void openSystemAutocorrectSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:typing", nullptr, nullptr, SW_SHOWNORMAL);
}

static std::wstring ownPath() {
    wchar_t path[1024];
    return std::wstring(path, GetModuleFileNameW(nullptr, path, 1024));
}

static std::wstring uninstallerPath() {
    const std::wstring exe = ownPath();
    return exe.substr(0, exe.find_last_of(L'\\')) + L"\\unins000.exe";
}

static bool launch(const std::wstring& exe, const std::wstring& args) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool canUninstall(std::string& whyNot) {
    if (GetFileAttributesW(uninstallerPath().c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    whyNot = "This copy of Inline was not installed with Setup. Quit Inline and delete its folder.";
    return false;
}

bool uninstallApplication(bool deleteData, std::string& problem) {
    if (!canUninstall(problem)) return false;
    // The user has already confirmed in Inline, so the uninstaller does not ask again.
    if (launch(uninstallerPath(), std::wstring(L"/SILENT /SUPPRESSMSGBOXES") + (deleteData ? L" /DELETEDATA=1" : L""))) return true;
    problem = "The uninstaller could not be started. Remove Inline from Windows Settings, under Installed apps.";
    return false;
}

void restartApplication() { launch(ownPath(), L"--restarted"); }
