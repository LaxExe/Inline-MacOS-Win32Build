#include "platform/win/focus/foreground_app.h"
#include "core/text/utf.h"
#include <algorithm>

static std::string lowered(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; });
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

static AppIdentity identifyProcess(DWORD pid) {
    AppIdentity app;
    app.pid = pid;
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process.valid()) return app;
    wchar_t path[1024];
    DWORD len = 1024;
    if (!QueryFullProcessImageNameW(process.get(), 0, path, &len)) return app;
    app.path = lowered(wideToUtf8(std::wstring(path, len)));
    app.exe = app.path.substr(app.path.find_last_of('\\') + 1);
    return app;
}

AppIdentity identifyWindow(HWND hwnd) {
    DWORD pid = 0;
    if (!hwnd || !GetWindowThreadProcessId(hwnd, &pid)) return {};
    AppIdentity app = identifyProcess(pid);
    if (app.exe != "applicationframehost.exe") return app;

    struct Ctx { DWORD host; DWORD found; } ctx{pid, 0};
    EnumChildWindows(hwnd, [](HWND child, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        DWORD childPid = 0;
        GetWindowThreadProcessId(child, &childPid);
        if (childPid && childPid != c->host) { c->found = childPid; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found ? identifyProcess(ctx.found) : app;
}

bool appMatches(const AppIdentity& app, const std::vector<std::string>& entries) {
    if (app.exe.empty()) return false;
    for (const auto& raw : entries) {
        const std::string e = lowered(raw);
        if (e.empty()) continue;
        if (e == app.exe || e == app.path || e + ".exe" == app.exe) return true;
    }
    return false;
}
