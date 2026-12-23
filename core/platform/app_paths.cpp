#include "core/platform/app_paths.h"
#include <cstdlib>
#include <filesystem>

static std::string envOr(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : fallback;
}

#ifdef _WIN32
static std::string tempFallback() {
    std::error_code ec;
    const auto p = std::filesystem::temp_directory_path(ec);
    return ec ? std::string(".") : p.string();
}
#endif

std::string appDataDirectory() {
#ifdef _WIN32
    return envOr("APPDATA", tempFallback()) + "\\Inline";
#else
    return envOr("HOME", ".") + "/Library/Application Support/Inline";
#endif
}

std::string appLogDirectory(const std::string& appName) {
#ifdef _WIN32
    return envOr("LOCALAPPDATA", tempFallback()) + "\\" + appName + "\\Logs";
#else
    return envOr("HOME", ".") + "/Library/Logs/" + appName;
#endif
}
