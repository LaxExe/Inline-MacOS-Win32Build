#pragma once

#include "platform/win/win_common.h"
#include <string>
#include <vector>

// Identity of the app that owns a window. exe is lower case, e.g. "winword.exe". Store apps are resolved through
// their frame host, so Calculator is "calculatorapp.exe" and not "applicationframehost.exe".
struct AppIdentity {
    DWORD pid = 0;
    std::string exe;
    std::string path;
};

AppIdentity identifyWindow(HWND hwnd);

// True if the app matches an entry. Entries are executable names, with or without ".exe", or full paths.
// Matching is exact, so excluding "word" can never also exclude "1password".
bool appMatches(const AppIdentity& app, const std::vector<std::string>& entries);
