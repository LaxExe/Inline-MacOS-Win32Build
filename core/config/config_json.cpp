#include "core/config/config_json.h"
#include "core/platform/app_paths.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cctype>

std::mutex configMutex;
AppConfig sharedConfig;

static std::string escapeJsonString(const std::string& s) {
    std::ostringstream o;
    for (char c : s) {
        if (c == '"') o << "\\\"";
        else if (c == '\\') o << "\\\\";
        else if (c == '\b') o << "\\b";
        else if (c == '\f') o << "\\f";
        else if (c == '\n') o << "\\n";
        else if (c == '\r') o << "\\r";
        else if (c == '\t') o << "\\t";
        else o << c;
    }
    return o.str();
}

std::string serializeConfig(const AppConfig& cfg) {
    std::ostringstream ss;
    ss << "{\n";
    ss << "  \"masterEnabled\": " << (cfg.masterEnabled ? "true" : "false") << ",\n";
    ss << "  \"launchAtLogin\": " << (cfg.launchAtLogin ? "true" : "false") << ",\n";
    ss << "  \"singleKeyUndoEnabled\": " << (cfg.singleKeyUndoEnabled ? "true" : "false") << ",\n";
    ss << "  \"splitRunTogetherWords\": " << (cfg.splitRunTogetherWords ? "true" : "false") << ",\n";
    ss << "  \"appTheme\": " << cfg.appTheme << ",\n";
    ss << "  \"toggleHotkey\": " << static_cast<uint32_t>(cfg.toggleHotkey) << ",\n";
    ss << "  \"addWordHotkeyIndex\": " << cfg.addWordHotkeyIndex << ",\n";
    ss << "  \"correctionAggressiveness\": " << cfg.correctionAggressiveness << ",\n";
    ss << "  \"maxDictionaryEditDistance\": " << cfg.maxDictionaryEditDistance << ",\n";
    ss << "  \"ignoreWords\": [";
    for (size_t i = 0; i < cfg.ignoreWords.size(); ++i) {
        ss << "\"" << escapeJsonString(cfg.ignoreWords[i]) << "\"";
        if (i + 1 < cfg.ignoreWords.size()) ss << ", ";
    }
    ss << "],\n";
    ss << "  \"replacements\": ["; // flat list: trigger, text, trigger, text
    for (size_t i = 0; i < cfg.replacements.size(); ++i) {
        if (i) ss << ", ";
        ss << "\"" << escapeJsonString(cfg.replacements[i].from) << "\", \"" << escapeJsonString(cfg.replacements[i].to) << "\"";
    }
    ss << "],\n";
    ss << "  \"learnFromUndo\": " << (cfg.learnFromUndo ? "true" : "false") << ",\n";
    ss << "  \"sentenceCorrectionEnabled\": " << (cfg.sentenceCorrectionEnabled ? "true" : "false") << ",\n";
    ss << "  \"sentenceCorrectionIntensity\": " << cfg.sentenceCorrectionIntensity << ",\n";
    ss << "  \"ghostTextEnabled\": " << (cfg.ghostTextEnabled ? "true" : "false") << ",\n";
    ss << "  \"acceptKey\": " << static_cast<uint32_t>(cfg.acceptKey) << ",\n";
    ss << "  \"predictionLength\": " << static_cast<int>(cfg.predictionLength) << ",\n";
    ss << "  \"smartPredictionsEnabled\": " << (cfg.smartPredictionsEnabled ? "true" : "false") << ",\n";
    ss << "  \"ghostAcceptMode\": " << cfg.ghostAcceptMode << ",\n";
    ss << "  \"ghostStyle\": " << cfg.ghostStyle << ",\n";
    ss << "  \"disabledApps\": [";
    for (size_t i = 0; i < cfg.disabledApps.size(); ++i) {
        ss << "\"" << escapeJsonString(cfg.disabledApps[i]) << "\"";
        if (i + 1 < cfg.disabledApps.size()) ss << ", ";
    }
    ss << "],\n";
    ss << "  \"ghostDisabledApps\": [";
    for (size_t i = 0; i < cfg.ghostDisabledApps.size(); ++i) {
        ss << "\"" << escapeJsonString(cfg.ghostDisabledApps[i]) << "\"";
        if (i + 1 < cfg.ghostDisabledApps.size()) ss << ", ";
    }
    ss << "],\n";
    ss << "  \"onboardingVersion\": " << cfg.onboardingVersion << "\n";
    ss << "}";
    return ss.str();
}

// Returns the offset of the value for a top-level key, or npos. Strings are skipped as whole tokens, so a
// vocabulary word that happens to look like a key can never be mistaken for one.
static size_t findValue(const std::string& s, const std::string& key) {
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] != '"') { ++i; continue; }
        const size_t start = ++i;
        while (i < s.size() && s[i] != '"') i += (s[i] == '\\') ? 2 : 1;
        if (i >= s.size()) return std::string::npos;
        const bool match = s.compare(start, i - start, key) == 0;
        ++i;
        size_t j = i;
        while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
        if (match && j < s.size() && s[j] == ':') {
            ++j;
            while (j < s.size() && std::isspace(static_cast<unsigned char>(s[j]))) ++j;
            return j;
        }
    }
    return std::string::npos;
}

static bool parseStrings(const std::string& s, size_t i, std::vector<std::string>& out) {
    if (i >= s.size() || s[i] != '[') return false;
    std::vector<std::string> items;
    for (++i; i < s.size(); ++i) {
        if (s[i] == ']') { out = std::move(items); return true; }
        if (s[i] != '"') continue;
        std::string item;
        for (++i; i < s.size() && s[i] != '"'; ++i) {
            if (s[i] != '\\' || i + 1 >= s.size()) { item.push_back(s[i]); continue; }
            switch (s[++i]) {
                case 'b': item.push_back('\b'); break;
                case 'f': item.push_back('\f'); break;
                case 'n': item.push_back('\n'); break;
                case 'r': item.push_back('\r'); break;
                case 't': item.push_back('\t'); break;
                default:  item.push_back(s[i]); break;
            }
        }
        items.push_back(std::move(item));
    }
    return false; // truncated file: keep the defaults
}

AppConfig deserializeConfig(const std::string& jsonStr, bool& outOk) {
    AppConfig cfg;
    outOk = false;

    // Check basic json object validity
    size_t start = jsonStr.find('{');
    size_t end = jsonStr.rfind('}');
    if (start == std::string::npos || end == std::string::npos || start >= end) {
        return cfg;
    }

    outOk = true;

    auto parseBool = [&](const std::string& key, bool& val) {
        const size_t at = findValue(jsonStr, key);
        if (at == std::string::npos) return;
        if (jsonStr.compare(at, 4, "true") == 0) val = true;
        else if (jsonStr.compare(at, 5, "false") == 0) val = false;
    };

    auto parseFloat = [&](const std::string& key, float& val) {
        const size_t at = findValue(jsonStr, key);
        if (at == std::string::npos || !std::isdigit(static_cast<unsigned char>(jsonStr[at]))) return;
        try { val = std::stof(jsonStr.substr(at, 24)); } catch (...) {}
    };

    auto parseInt = [&](const std::string& key, int& val, bool* found = nullptr) {
        const size_t at = findValue(jsonStr, key);
        const bool ok = at != std::string::npos && at < jsonStr.size() && std::isdigit(static_cast<unsigned char>(jsonStr[at]));
        if (found) *found = ok;
        if (!ok) return;
        try { val = std::stoi(jsonStr.substr(at, 12)); } catch (...) {}
    };

    auto parseStringArray = [&](const std::string& key, std::vector<std::string>& list) {
        const size_t at = findValue(jsonStr, key);
        if (at != std::string::npos) parseStrings(jsonStr, at, list);
    };

    parseBool("masterEnabled", cfg.masterEnabled);
    parseBool("launchAtLogin", cfg.launchAtLogin);
    parseBool("singleKeyUndoEnabled", cfg.singleKeyUndoEnabled);
    parseBool("splitRunTogetherWords", cfg.splitRunTogetherWords);
    parseInt("appTheme", cfg.appTheme);
    int hotkeyInt = 0;
    parseInt("toggleHotkey", hotkeyInt);
    if (hotkeyInt > 0) cfg.toggleHotkey = static_cast<KeyCode>(hotkeyInt);
    parseInt("addWordHotkeyIndex", cfg.addWordHotkeyIndex);

    parseFloat("correctionAggressiveness", cfg.correctionAggressiveness);
    parseInt("maxDictionaryEditDistance", cfg.maxDictionaryEditDistance);
    parseStringArray("ignoreWords", cfg.ignoreWords);
    std::vector<std::string> pairs;
    parseStringArray("replacements", pairs);
    for (size_t i = 0; i + 1 < pairs.size(); i += 2) cfg.replacements.push_back({pairs[i], pairs[i + 1]});
    parseBool("learnFromUndo", cfg.learnFromUndo);

    parseBool("sentenceCorrectionEnabled", cfg.sentenceCorrectionEnabled);
    parseFloat("sentenceCorrectionIntensity", cfg.sentenceCorrectionIntensity);
    parseBool("ghostTextEnabled", cfg.ghostTextEnabled);

    int acceptKeyInt = static_cast<int>(KeyCode::Tab);
    parseInt("acceptKey", acceptKeyInt);
    cfg.acceptKey = static_cast<KeyCode>(acceptKeyInt);

    int predLenInt = static_cast<int>(AppConfig::PredictionLength::Balanced);
    parseInt("predictionLength", predLenInt);
    if (predLenInt >= 0 && predLenInt <= 3) {
        cfg.predictionLength = static_cast<AppConfig::PredictionLength>(predLenInt);
    }

    parseBool("smartPredictionsEnabled", cfg.smartPredictionsEnabled);
    int acceptMode = 0;
    parseInt("ghostAcceptMode", acceptMode);
    cfg.ghostAcceptMode = (acceptMode == 1) ? 1 : 0;

    int styleInt = 1;
    parseInt("ghostStyle", styleInt);
    if (styleInt >= 0 && styleInt <= 2) cfg.ghostStyle = styleInt;

    parseStringArray("disabledApps", cfg.disabledApps);
    parseStringArray("ghostDisabledApps", cfg.ghostDisabledApps);

    bool foundOnboarding = false;
    int onboardingVer = 1;
    parseInt("onboardingVersion", onboardingVer, &foundOnboarding);
    cfg.onboardingVersion = foundOnboarding ? onboardingVer : 1;

    return cfg;
}

std::string getDefaultConfigPath() {
    const std::string dir = appDataDirectory();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir + "/config.json";
}

bool saveConfigToFile(const AppConfig& cfg, const std::string& path) {
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    // Write beside the target and swap it in, so a crash or power loss mid-write cannot wipe the user's words.
    std::filesystem::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out << serializeConfig(cfg);
        out.flush();
        if (!out.good()) return false;
    }
    std::filesystem::rename(tmp, p, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

bool migrateConfigIfNeeded(AppConfig& cfg) {
    // v1.5: Ghost Writer is off by default for everyone (including upgrades from v1.2/v1.3/v1.4)
    // until the user explicitly enables it in Settings, the menu bar, or via Cmd+Option+Shift+G.
    if (cfg.onboardingVersion < 3) {
        cfg.ghostTextEnabled = false;
        cfg.onboardingVersion = 3;
        return true;
    }
    return false;
}
