#include "date.hpp"

#include <cstdlib>
#include <fstream>

namespace tv {
namespace {
std::string_view env(const char* key) {
    const char* value = std::getenv(key);
    return value ? value : "";
}

fs::path configHome() {
    if (auto config = env("XDG_CONFIG_HOME"); !config.empty()) return config;
    if (auto home = env("HOME"); !home.empty()) return fs::path(home) / ".config";
    return {};
}

// Like the bar clock, take names from Omarchy's display language, not LC_TIME.
std::string language(const fs::path& config) {
    fs::path file = env("OMARCHY_LANGUAGE_FILE");
    if (file.empty() && !config.empty()) file = config / "omarchy/language";
    std::string code;
    std::ifstream(file) >> code;
    if (code == "es-MX") return "es";
    if (code == "de" || code == "fr" || code == "es" || code == "it") return code;
    return "en";
}

int regionOrder(const fs::path& config) {
    // omarchy-region-formats writes this before the session environment catches up.
    std::string locale(env("LC_TIME"));
    if (!config.empty()) {
        std::ifstream file(config / "uwsm/env.d/51-omarchy-region");
        constexpr std::string_view prefix = "export LC_TIME=";
        for (std::string line; std::getline(file, line);) {
            if (line.starts_with(prefix)) {
                locale = line.substr(prefix.size());
                break;
            }
        }
    }
    const auto code = locale.substr(0, locale.find('.'));
    if (code == "en_US" || code == "fil_PH") return 1;
    for (auto iso : {"en_CA", "en_DK", "hu_HU", "ja_JP", "ko_KR", "zh_CN", "zh_TW",
                     "si_LK", "lt_LT", "lv_LV", "fa_IR"})
        if (code == iso) return 2;
    return 0;
}

int dateOrder(const fs::path& config) {
    // In Qt formats ddd/dddd are weekday names, not the day of the month.
    auto format = env("OMAVIBETV_CLOCK");
    bool quoted = false, day = false, month = false;
    char first = 0;
    while (!format.empty()) {
        const char token = format.front();
        const auto count = format.find_first_not_of(token);
        const auto length = count == format.npos ? format.size() : count;
        format.remove_prefix(length);
        if (token == '\'' && length % 2) quoted = !quoted;
        if (quoted) continue;
        if (token == 'd' && length <= 2) day = true;
        else if (token == 'M') month = true;
        else if (token != 'y' || length < 2) continue;
        if (!first) first = token;
    }
    if (!day || !month) return regionOrder(config);
    return first == 'y' ? 2 : first == 'M' ? 1 : 0;
}
} // namespace

Json dateStyle() {
    const auto config = configHome();
    return {{"language", language(config)}, {"order", dateOrder(config)}};
}
} // namespace tv
