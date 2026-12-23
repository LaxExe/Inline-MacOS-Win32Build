#pragma once

#include <string>

// Per-user folder for config.json.
//   macOS:   ~/Library/Application Support/Inline
//   Windows: %APPDATA%\Inline
std::string appDataDirectory();

// Per-user folder for logs.
//   macOS:   ~/Library/Logs/<appName>
//   Windows: %LOCALAPPDATA%\<appName>\Logs
std::string appLogDirectory(const std::string& appName);
