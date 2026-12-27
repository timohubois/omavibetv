#include "telemetry.hpp"
#include "agents.hpp"

#include <curl/curl.h>
#include <glib.h>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <thread>

namespace tv {
namespace {
using namespace std::chrono_literals;
constexpr auto unavailable = "data_unavailable";
constexpr auto locationUrl = "https://geo.omarchy.org/";

std::string env(const char* key) {
    const char* value = getenv(key);
    return value ? value : "";
}

fs::path base(const char* key, const fs::path& fallback) {
    fs::path path = env(key);
    return path.is_absolute() ? path : fallback;
}

} // namespace

Json readTelemetryFile(const fs::path& path) {
    std::ifstream input(path, std::ios::ate);
    if (!input || input.tellg() <= 0 || input.tellg() > 2 * 1024 * 1024)
        return Json::object();
    std::string bytes(size_t(input.tellg()), '\0');
    if (!input.seekg(0).read(bytes.data(), bytes.size())) return Json::object();
    auto data = Json::parse(bytes, nullptr, false);
    if (!data.is_object() && !data.is_array()) return Json::object();
    return data;
}

std::time_t timestamp(const std::string& iso) {
    if (iso.empty() || iso.find('\0') != iso.npos) return 0;
    auto* date = g_date_time_new_from_iso8601(iso.c_str(), nullptr);
    if (!date) return 0;
    auto result = g_date_time_to_unix(date);
    g_date_time_unref(date);
    return result;
}

namespace {
Json readObject(const fs::path& path) {
    auto data = readTelemetryFile(path);
    if (!data.is_object()) return Json::object();
    return data;
}

struct Sample {
    uint64_t idle = 0, total = 0;
    std::map<std::string, std::pair<uint64_t, uint64_t>> traffic;
};

Sample sample(const fs::path& proc) {
    Sample result;
    std::string line, name;
    std::ifstream stat(proc / "stat");
    std::getline(stat, line);
    std::istringstream cpu(line);
    cpu >> name;
    require(name == "cpu", unavailable);
    // Guest ticks are included already in user/nice. Idle is the fourth field.
    for (int i = 0; i < 8; ++i) {
        uint64_t ticks;
        if (!(cpu >> ticks)) {
            require(i >= 4, unavailable);
            break;
        }
        result.total += ticks;
        if (i == 3) result.idle = ticks;
    }
    std::ifstream network(proc / "net/dev");
    while (std::getline(network, line)) {
        auto colon = line.find(':');
        if (colon == line.npos) continue;
        line[colon] = ' ';
        std::istringstream values(line);
        uint64_t rx, ignored, tx;
        if (!(values >> name >> rx) || name == "lo") continue;
        for (int i = 0; i < 7; ++i) values >> ignored;
        if (values >> tx) result.traffic[name] = {rx, tx};
    }
    return result;
}

int memory(const fs::path& proc) {
    std::ifstream input(proc / "meminfo");
    std::string line, key;
    uint64_t total = 0, available = UINT64_MAX;
    while (std::getline(input, line)) {
        std::istringstream entry(line);
        uint64_t kb;
        if (!(entry >> key >> kb)) continue;
        if (key == "MemTotal:") total = kb;
        if (key == "MemAvailable:") available = kb;
    }
    require(total && available <= total, unavailable);
    return std::lround(100.0 * (total - available) / total);
}

int temperature(const fs::path& sys) {
    int hottest = -1;
    for (bool hwmon : {false, true}) {
        std::error_code ec;
        auto dir = sys / (hwmon ? "class/hwmon" : "class/thermal");
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& sensor = it->path();
            std::string type;
            std::ifstream(sensor / (hwmon ? "name" : "type")) >> type;
            if (type != "coretemp" && type != "k10temp" && type != "zenpower" &&
                type != "x86_pkg_temp" && !type.starts_with("cpu")) continue;
            int value;
            if (std::ifstream(sensor / (hwmon ? "temp1_input" : "temp")) >> value &&
                value >= 0 && value <= 200000)
                hottest = std::max(hottest, (value + 500) / 1000);
        }
        if (hottest != -1) break;
    }
    return hottest;
}

Json systemStats(const fs::path& root) {
    const auto proc = root / "proc";
    const auto first = sample(proc);
#ifdef OMAVIBETV_SIMULATED
    const auto last = sample(root / "proc-next");
    const double seconds = 0.25;
#else
    const auto start = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(250ms);
    const auto last = sample(proc);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
#endif
    const auto ticks = last.total - first.total, idle = last.idle - first.idle;
    require(last.total > first.total && idle <= ticks, unavailable);
    double rx = 0, tx = 0;
    bool measured = false;
    for (const auto& [name, bytes] : last.traffic) {
        auto it = first.traffic.find(name);
        if (it == first.traffic.end()) continue;
        const auto& before = it->second;
        if (bytes.first < before.first || bytes.second < before.second) continue;
        rx += bytes.first - before.first;
        tx += bytes.second - before.second;
        measured = true;
    }
    auto rate = [&](double bytes) {
        return measured ? std::lround(std::min(bytes / (1024 * seconds), double(INT_MAX))) : -1;
    };
    return {{"cpu", std::lround(100.0 * (ticks - idle) / ticks)}, {"ram", memory(proc)},
            {"temp", temperature(root / "sys")}, {"down", rate(rx)}, {"up", rate(tx)}};
}

// Match omarchy.weather: explicit widget units, pinned country, then locale.
bool imperial(const fs::path& home, std::string country) {
    auto shell = readObject(home / ".config/omarchy/shell.json");
    if (shell["bar"].is_object()) {
        for (const auto& group : shell["bar"]["layout"]) {
            for (const auto& widget : group) {
                if (!widget.is_object() || widget.value("id", "") != "omarchy.weather") continue;
                auto unit = widget.value("unit", "");
                for (auto& c : unit) c = g_ascii_tolower(c);
                if (unit == "metric" || unit == "imperial") return unit == "imperial";
            }
        }
    }
    if (country.size() != 2) {
        auto locale = env("LC_ALL");
        if (locale.empty()) locale = env("LC_MEASUREMENT");
        if (locale.empty()) locale = env("LANG");
        if (locale == "my" || locale.starts_with("my_") || locale.starts_with("my-")) return true;
        auto sep = locale.find_first_of("_-.");
        if (sep == locale.npos) return false;
        country = locale.substr(sep + 1, 2);
    }
    for (char& c : country) c = g_ascii_toupper(c);
    return country == "US" || country == "LR" || country == "MM";
}

std::string placeName(const std::string& name) {
    std::unique_ptr<char, decltype(&g_free)> ascii(g_str_to_ascii(name.c_str(), "C"), g_free);
    std::string result;
    for (const char* c = ascii.get(); *c && result.size() < 24; ++c) {
        if (g_ascii_isalnum(*c) || *c == '-' || *c == '.' || *c == '\'') result += *c;
        else if (!result.empty() && result.back() != ' ') result += ' ';
    }
    if (result.ends_with(' ')) result.pop_back();
    return result.empty() ? "Local" : result;
}

#ifdef OMAVIBETV_SIMULATED
Json weatherRequest(const std::string& url, long) {
    return readObject(fs::path(env("TEST_TELEMETRY_ROOT")) /
                      (url == locationUrl ? "geo.json" : "open-meteo.json"));
}
#else
size_t receive(char* data, size_t size, size_t count, void* context) {
    auto& body = *static_cast<std::string*>(context);
    if (size * count > 32768 - body.size()) return 0;
    body.append(data, size * count);
    return size * count;
}

Json weatherRequest(const std::string& url, long timeoutMs) {
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    require(bool(curl), unavailable);
    auto option = [&](CURLoption key, auto value) {
        require(curl_easy_setopt(curl.get(), key, value) == CURLE_OK, unavailable);
    };
    std::string body;
    body.reserve(32768);
    option(CURLOPT_PROXY, "");
    option(CURLOPT_URL, url.c_str());
    option(CURLOPT_USERAGENT, "OmaVibeTV");
    option(CURLOPT_CONNECTTIMEOUT_MS, 3000L);
    option(CURLOPT_TIMEOUT_MS, timeoutMs);
    option(CURLOPT_WRITEFUNCTION, receive);
    option(CURLOPT_WRITEDATA, &body);
    // The two public addresses of a dual-stack network can geolocate to
    // different cities. Prefer IPv6 for the lookup rather than racing the
    // families. Keep the forecast request on curl's normal connection policy.
    if (url == locationUrl) {
        option(CURLOPT_IPRESOLVE, long(CURL_IPRESOLVE_V6));
        option(CURLOPT_TIMEOUT_MS, 1500L);
    }
    auto rc = curl_easy_perform(curl.get());
    if (url == locationUrl && (rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_COULDNT_CONNECT ||
                               rc == CURLE_OPERATION_TIMEDOUT)) {
        body.clear();
        option(CURLOPT_IPRESOLVE, long(CURL_IPRESOLVE_V4));
        option(CURLOPT_TIMEOUT_MS, timeoutMs - 1500L);
        rc = curl_easy_perform(curl.get());
    }
    long status = 0;
    require(rc == CURLE_OK &&
                curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status) == CURLE_OK &&
                status == 200, unavailable);
    return Json::parse(body, nullptr, false);
}
#endif

Json forecast(const Json& report, bool useF, std::time_t now) {
    const auto& current = report.at("current");
    const auto& daily = report.at("daily");
    const auto& offset = report.at("utc_offset_seconds");
    require(offset.is_number_integer() && std::abs(offset.get<double>()) <= 14 * 3600, unavailable);
    const auto local = now + offset.get<int>();
    const auto observed = timestamp(current.at("time").get<std::string>() + ":00Z");
    require(observed <= local + 60 && local - observed <= 1800, unavailable);
    auto temp = [&](const Json& value) {
        require(value.is_number(), unavailable);
        double degrees = value.get<double>();
        if (useF) degrees = degrees * 9 / 5 + 32;
        require(degrees >= -150 && degrees <= 150, unavailable);
        return int(std::floor(degrees + 0.5)); // Omarchy uses Math.round.
    };
    auto code = [](const Json& value) {
        require(value.is_number_integer() && value.get<double>() >= 0 && value.get<double>() <= 99,
                unavailable);
        return value.get<int>();
    };
    std::string days;
    int weekday = 0;
    for (int i = 0; i < 3; ++i) {
        auto day = local + i * 86400;
        std::tm date{};
        char expected[11];
        require(gmtime_r(&day, &date) && strftime(expected, sizeof(expected), "%F", &date) &&
                    daily.at("time").at(i) == expected, unavailable);
        if (!i) weekday = date.tm_wday;
        int low = temp(daily.at("temperature_2m_min").at(i));
        int high = temp(daily.at("temperature_2m_max").at(i));
        require(low <= high, unavailable);
        if (i) days += ',';
        days += std::to_string(low) + "," + std::to_string(high) + "," +
                std::to_string(code(daily.at("weather_code").at(i)));
    }
    const auto& daylight = current.at("is_day");
    require(daylight.is_number_integer() && (daylight == 0 || daylight == 1), unavailable);
    return {{"now", temp(current.at("temperature_2m"))}, {"code", code(current.at("weather_code"))},
            {"night", daylight == 0},
            {"unit", useF ? "F" : "C"}, {"forecast", days}, {"weekday", weekday}};
}

double coordinate(const Json& value) {
    if (value.is_number()) return value.get<double>();
    const auto& text = value.get_ref<const std::string&>();
    char* end = nullptr;
    const auto number = g_ascii_strtod(text.c_str(), &end);
    require(!text.empty() && end == text.c_str() + text.size(), unavailable);
    return number;
}

Json weather(const fs::path& home, std::time_t now, bool* needsPin, bool allowAutoLocation) {
    const auto path = home / ".local/state/omarchy/settings/weather.json";
    // Never replace a configured, corrupt or unreadable pin with an IP lookup.
    std::error_code ec;
    const bool automatic = allowAutoLocation && fs::symlink_status(path, ec).type() == fs::file_type::not_found
                           && ec == std::errc::no_such_file_or_directory;
    if (needsPin) *needsPin = !automatic;
    auto location = automatic ? weatherRequest(locationUrl, 4000L) : readObject(path);
    const auto lat = coordinate(location.at("latitude"));
    const auto lon = coordinate(location.at("longitude"));
    require(std::abs(lat) <= 90 && std::abs(lon) <= 180, unavailable);
    if (needsPin) *needsPin = false;
    const auto coordinates = "latitude=" + std::to_string(lat) + "&longitude=" + std::to_string(lon);
    const bool useF = imperial(home, location.value("country", ""));
    const auto place = placeName(location.value("name", ""));

    auto report = weatherRequest("https://api.open-meteo.com/v1/forecast?" + coordinates +
        "&current=temperature_2m,weather_code,is_day&daily=temperature_2m_min,temperature_2m_max,weather_code"
        "&forecast_days=3&temperature_unit=celsius&timezone=auto", 8000L);
    auto result = forecast(report, useF, now);
    result["place"] = place;
    return result;
}
} // namespace

Json telemetry(std::string_view action, bool* needsPin, bool allowAutoLocation) {
    require(action == "agents" || action == "system" || action == "weather", "usage");
#ifdef OMAVIBETV_SIMULATED
    const fs::path root = env("TEST_TELEMETRY_ROOT");
    require(root.is_absolute(), unavailable);
    const std::time_t now = 1735732800; // 2025-01-01 12:00 UTC
#else
    const fs::path root = "/";
    const auto now = std::time(nullptr);
#endif
    Json result;
    try {
        if (action == "system") {
            result = systemStats(root);
        } else {
            fs::path home = env("HOME");
            require(home.is_absolute(), unavailable);
            if (action == "agents") {
                return agentCards(home, base("XDG_STATE_HOME", home / ".local/state"), now);
            } else {
                result = weather(home, now, needsPin, allowAutoLocation);
            }
        }
    } catch (const Error&) {
        // No reading: clear rather than refreshing the old value's lifetime.
    } catch (const Json::exception&) {
        // Invalid local state or incomplete Open-Meteo response.
    }
    if (action == "agents") return Json::array();
    if (result.is_null()) result = {{"clear", true}};
    result["kind"] = "request";
    result["op"] = action;
    return result;
}
} // namespace tv
