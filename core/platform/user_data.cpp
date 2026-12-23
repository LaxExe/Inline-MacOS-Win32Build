#include "core/platform/user_data.h"
#include "core/platform/app_paths.h"
#include <filesystem>

std::vector<std::string> userDataFiles() {
    const std::string data = appDataDirectory(), logs = appLogDirectory("Inline");
    return {data + "/config.json", data + "/config.json.tmp", data + "/stats.txt", logs + "/app.log", logs + "/diagnostic.log"};
}

std::vector<std::string> deleteUserData() {
    namespace fs = std::filesystem;
    std::vector<std::string> failed;
    for (const std::string& file : userDataFiles()) {
        std::error_code ec;
        fs::remove(file, ec); // a missing file is not an error
        if (ec) failed.push_back(file);
    }
    // remove() refuses a folder that still has something in it, which is exactly what we want.
    std::error_code ignored;
    const fs::path logs = appLogDirectory("Inline");
    fs::remove(logs, ignored);
#ifdef _WIN32
    fs::remove(logs.parent_path(), ignored); // %LOCALAPPDATA%\Inline only exists to hold Logs
#endif
    fs::remove(appDataDirectory(), ignored);
    return failed;
}
