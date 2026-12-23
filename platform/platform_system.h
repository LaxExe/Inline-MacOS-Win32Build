#pragma once

// System helpers with one name on every platform: appearance, installed apps, login item, permission state.
#ifdef _WIN32
#include "platform/win/system/win_system.h"
#else
#include "platform/mac/login/login_item.h"
#include "platform/mac/permissions.h"
inline bool isAppsThemeDark() { return isSystemInDarkMode(); } // macOS has a single appearance
#endif
