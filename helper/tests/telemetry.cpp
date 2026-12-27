#include "telemetry.hpp"
#include "agents.hpp"

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#ifndef OMAVIBETV_SIMULATED
#error Telemetry tests must not use the host procfs, sensors or network
#endif

namespace {
using namespace tv;
fs::path root;
bool emitAgents = false;

void put(const fs::path& path, const std::string& data) {
    fs::create_directories((root / path).parent_path());
    require(bool(std::ofstream(root / path) << data), "write fixture");
}

void check(std::string_view action, Json fields, const char* scenario) {
    fields["kind"] = "request";
    fields["op"] = action;
    const auto actual = telemetry(action);
    require(actual == fields && actual.dump().size() <= 255, scenario);
}

const Json clear = {{"clear", true}};

void cards(const Json& expected, const char* scenario) {
    auto actual = telemetry("agents");
    for (const auto& card : actual) {
        const auto& value = card.get_ref<const std::string&>();
        require(value.size() < 100, "agent card length");
        std::istringstream fields(value);
        std::string row;
        for (int i = 0; std::getline(fields, row, '|'); ++i) {
            if (i < 3) {
                require(row.size() <= (i == 0 ? 16 : i == 1 ? 15 : 8), "agent header length");
                continue;
            }
            auto comma = row.find(',');
            require(comma == row.npos ? row.size() <= 26 : row.size() <= 30 && comma <= 11, "agent row length");
        }
    }
    // Optional input for agents-native.mjs. Only read the isolated fixtures
    // created here, never a user's state or the installed Agents collector.
    if (emitAgents) {
        auto records = [](const fs::path& dir) {
            Json result = Json::object();
            if (fs::exists(dir)) for (auto& file : fs::directory_iterator(dir))
                result[file.path().filename().string()] = readTelemetryFile(file.path());
            return result;
        };
        auto state = root / "fixture-state/omarchy/agents";
        auto pref = [](const char* path) {
            std::string value;
            std::getline(std::ifstream(root / ".config/omarchy/defaults" / path), value);
            return value;
        };
        Json test = {{"defaultAgent", pref("agent")}, {"pin", pref("local-model")},
                     {"scenario", scenario}, {"cards", actual}, {"usage", records(state / "usage")},
                     {"order", readTelemetryFile(state / "order.json")},
                     {"shell", readTelemetryFile(root / ".config/omarchy/shell.json")},
                     {"snapshots", records(root / "Sync")},
                     {"local", records(root / ".local/state/omarchy/agent-local")},
                     {"added", readTelemetryFile(state / "local-models.json")}};
        std::puts(test.dump().c_str());
    }
    if (actual != expected) {
        std::fprintf(stderr, "got %s\n", actual.dump().c_str());
        throw Error(scenario);
    }
}

void agents() {
    const fs::path state = "fixture-state/omarchy/agents";
    const auto dir = state / "usage";
    const fs::path shell = ".config/omarchy/shell.json";
    setenv("XDG_STATE_HOME", (root / "fixture-state").c_str(), 1);
    setenv("TZ", "UTC", 1);
    cards(Json::array(), "no agent data");

    put(dir / "claude.json", R"({"id":"claude","usageStatusText":"Waiting for auth"})");
    put(dir / "codex.json", R"({"id":"codex","usageStatusText":"Sign-in expired"})");
    cards(Json::array(), "auth states alone never create a subscription");
    put(dir / "claude.json", R"({"id":"claude","ready":true,"usageStatusText":"Waiting for auth",
        "resetCredits":{"available":4},"authHelpText":"do not display"})");
    put(dir / "codex.json", R"({"id":"codex","usageStatusText":"Sign-in expired","tierLabel":"Pro"})");
    put(dir / "cursor.json", R"({"id":"cursor","todayTotalTokens":123,"recentDays":[
        {"date":"2025-01-01","messageCount":123}],"modelUsage":{"gpt-5":{"inputTokens":123}}})");
    put(dir / "grok.json", R"({"ready":true,"tierLabel":"Plus","limits":[{"percent":0.1}],
        "todayPrompts":12})");
    put(dir / "muse.json", R"({"id":"muse","totalSessions":42,"usageStatusText":"Waiting for auth"})");
    put(dir / "openrouter.json", R"({"id":"openrouter","balance":{"remaining":-1},"spend":{"amount":"?"}})");
    cards(Json::array(), "no phantom providers for auth, invalid ledgers, tokens alone or missing id");
    put(dir / "claude.json", R"({"id":"claude","usageStatusText":"Sign-in expired","todayPrompts":2})");
    put(dir / "codex.json", R"({"id":"codex","accounts":[{"label":"private","plan":"Not a mirror",
        "limits":[{"percent":0.1}]}]})");
    put(dir / "kimi.json", R"({"id":"kimi","tierLabel":"pro","activeDays":1})");
    put(dir / "muse.json", R"({"id":"muse","ready":true,"tierLabel":"Plus","usageStatusText":"Waiting for auth"})");
    cards({"kimi|Kimi||Plan Pro|", "muse|Muse|Plus|Waiting for auth|"},
          "skip an empty provider line; plan qualifies through history or readiness");
    fs::remove_all(root / dir);

    Json all = Json::array();
    const std::map<std::string, std::string> native = {
        {"agy","Gemini"}, {"claude","Claude"}, {"codex","Codex"}, {"copilot","GitHub Copilot"},
        {"cursor","Cursor"}, {"deepseek","DeepSeek"}, {"devin","Devin"}, {"fireworks","Fireworks"},
        {"grok","Grok"}, {"grokbot","Grok Bot"}, {"hermes","Hermes"}, {"kimchi","Kimchi"},
        {"kimi","Kimi"}, {"local","Local models"}, {"minimax","MiniMax"}, {"muse","Muse"},
        {"ollama","Ollama Cloud"}, {"opencode","OpenCode"}, {"openrouter","OpenRouter"},
        {"qwen","Qwen Code"}, {"synthetic","Synthetic"}, {"vibe","Mistral Vibe"}, {"zai","Z.ai"}
    };
    for (const auto& [id, name] : native) {
        put(dir / (id + ".json"), Json{{"id", id}, {"name", "private"}, {"ready", true},
            {"updatedAt", "2025-01-01T11:58:00Z"}, {"tierLabel", "Plus"}}.dump());
        all.push_back(id + "|" + name + "||Plan Plus|");
    }
    cards(all, "all native ids, plan only, alphabetical discovery");
    fs::remove_all(root / dir);
    put(dir / "one.json", R"({"id":"grok","balance":{"remaining":"0"}})");
    put(dir / "one-extra.json", R"({"id":"codex","limits":[{"label":"30 mins","percent":0.1}]})");
    cards({"grok|Grok||Balance $0.00|", "codex|Codex||Session,90,-1|"},
          "sort file stems before extension; zero balances still count");
    fs::remove_all(root / dir);
    put(dir / "codex.json", R"json({"id":"codex","accountName":"secret@example.org",
        "limitsFetchedAt":1735732799000,"limits":[{"title":"Mirror","percent":0}],
        "accounts":[{"id":"private","label":"work","plan":"Pro","active":true,
          "fetchedAt":1735732799000,"limits":[
            {"label":"5h window","percent":0.312,"resetsAt":"2025-01-01T14:00:00+01:00"},
            {"label":"Weekly (7-day)","percent":1,"resetsAt":"2025-01-03T12:00:00Z"},
            {"label":"5h window","title":"Fable Session","percent":0.99},
            {"title":"Fable Weekly","percent":0.02},{"label":"Spend limit","percent":0.9}],
          "resetCredits":{"available":2,"nextExpiresAt":"2025-01-01T14:00:00Z"}},
          {"id":"personal","email":"private@example.org","label":"home","plan":"Plus",
           "stale":true,"fetchedAt":1735732799000,"usageStatusText":"Sign-in expired",
           "authHelpText":"private","limits":[{"label":"Daily","percent":0.75}]}]})json");
    put(dir / "claude.json", R"json({"id":"claude","updatedAt":"2025-01-01T11:46:05.001234+00:00","limits":[
        {"label":"Session (5-hour)","percent":0,"resetsAt":""},
        {"label":"Weekly (7-day)","percent":0.9,"resetsAt":"2025-01-01T12:00:00Z"}]})json");
    put(dir / "third.json", R"({"id":"internal","name":"My Agent","limitsFetchedAt":1735731000000,
        "updatedAt":"2025-01-01T12:00:00Z","limits":[null,{"percent":"0.5"},{"percent":2},
        {"label":"Hourly","percent":0.006,"resetsAt":"2025-01-01T12:01:00Z"},
        {"title":"Monthly","percent":0.3,"resetsAt":"2500-01-01T12:00:00Z"}]})");
    put(dir / "bad.json", "not JSON");
    put(dir / "grok.json", R"({"id":"grok","limits":[{"percent":0.5}],"todayTotalTokens":700})");
    put(state / "order.json", R"(["codex/private@example.org","internal","claude","codex/private"])");
    put(shell, R"({"bar":{"layout":{"right":[{"id":"omarchy.agents","providers":{"grok":{"enabled":false}}}]}}})");
    cards({"codex|Codex #2|Stale|Daily,25,-1|",
           "codex|Codex #2|Stale|Sign-in expired|Plan Plus",
           "agent|My Agent||Limit,50,-1|Limit,0,-1",
           "agent|My Agent||Hourly,99,60|Monthly,70,-1",
           "claude|Claude||Session,100,-1|Weekly,100,-1",
           "codex|Codex #1*|Pro|Session,69,3600,1|Weekly,0,172800,98",
           "codex|Codex #1*|Pro|Spend limit,10,-1|", "codex|Codex #1*|Pro|Free resets 2 (2h)|"},
          "account order and active marker, expired, old and scoped limits, disabled provider");
    fs::remove_all(root / dir);
    put(dir / "claude.json", R"json({"id":"claude","limitsStale":true,"limits":[
        {"title":"Fable Weekly","percent":0.9},{"title":"Fable Monthly","percent":0.5},
        {"label":"Weekly (7-day)","percent":0.3,"resetsAt":"2025-01-02T12:00:00Z"},
        {"label":"30m window","percent":0.5,"resetsAt":"2025-01-01T10:00:00Z"},
        {"title":"Fable Session","percent":0.8,"resetsAt":"2025-01-01T12:00:00Z"},
        {"label":"Daily (est.)","percent":0.2}]})json");
    put(dir / "cursor.json", R"({"id":"cursor","limits":[
        {"title":"Monthly","percent":0.1},{"title":"Auto models Monthly","percent":0.4},
        {"title":"Named models Monthly","percent":0.9},{"title":"On-demand $2 / $20 Monthly","percent":0.1}]})");
    put(dir / "copilot.json", R"({"id":"copilot","tierLabel":"Business","limits":[
        {"title":"Eleven chars","percent":0,"resetsAt":"2090-01-01T12:00:00Z"},
        {"title":"Monthly","percent":0,"resetsAt":"2090-01-01T12:00:00Z"},
        {"title":"Team Monthly","percent":0}]})");
    cards({"claude|Claude|Stale|Weekly,70,86400,10|Session,100,-1,100",
           "claude|Claude|Stale|Daily,80,-1|Fable M,50,-1",
           "copilot|GitHub Copilot|Business|Eleven char,100,2051222400|Monthly,100,2051222400,100",
           "cursor|Cursor||Monthly,90,-1,60|Auto M 40% used",
           "cursor|Cursor||Named M 90% used|On-demand M 10% used"},
          "base clocks first, unpaired scoped limit, multiple model ticks and bounded rows");
    fs::remove_all(root / dir);
    put(dir / "openrouter.json", R"({"id":"openrouter","balance":{"remaining":35.5},
        "accounts":[{"id":"one","active":true,"fetchedAt":1735732799000},
        {"id":"two","active":false,"plan":"Pro"}]})");
    cards({"openrouter|OpenRouter #1*||Balance $35.50|", "openrouter|OpenRouter #2|Pro|Balance $35.50|"},
          "expanded account lines inherit the provider ledger");
    fs::remove_all(root / dir);
    put(dir / "deepseek.json", R"({"id":"deepseek","updatedAt":"2025-01-01T11:59:00Z",
        "balance":{"remaining":12.5,"funded":50,"currency":"EUR"},"tierLabel":"Prepaid",
        "spend":{"amount":3.01,"estimated":true}})");
    put(dir / "fireworks.json", R"({"id":"fireworks","limitsFetchedAt":1735732799000,
        "spend":{"amount":78,"cap":100,"days":[2,4.5],"utc":true},"usageStatusText":"private /home/me"})");
    put(dir / "synthetic.json", R"({"id":"synthetic","balance":{"remaining":-1},
        "spend":{"amount":"3.01","estimated":true,"days":[2,4.5],"utc":true}})");
    put(dir / "private.json", R"({"id":"host-secret","name":"alice@example.org","tierLabel":"private.net",
        "limits":[{"title":"/home/private","percent":0.9},{"label":"a|b,@","percent":0.899}],
        "balance":{"remaining":-1},"authHelpText":"secret"})");
    cards({"deepseek|DeepSeek|Prepaid|Balance EUR12.50|Funded EUR50.00",
           "agent|Agent||Limit,10,-1|Limit,11,-1"},
          "keep prepaid balances but omit spend, cap, estimates, daily costs and unsafe fields");
    fs::remove_all(root / dir);
    put(dir / "hermes.json", R"({"id":"hermes","updatedAt":"2025-01-01T11:59:00Z",
        "todayTotalTokens":1000,"todayPrompts":3,"todaySessions":1,"recentDays":[
        {"date":"2024-12-25","messageCount":10000},{"date":"2024-12-31","messageCount":3000},
        {"date":"2025-01-01","messageCount":1000}],"modelUsage":{"gpt-5.3":{"outputTokens":950},
        "claude-opus-4-8-20250101":{"cacheCreationInputTokens":600},
        "claude-opus-4-8-20241201":{"cacheReadInputTokens":400}}})");
    put(dir / "kimi.json", R"({"id":"kimi","updatedAt":"2025-01-01T11:58:00Z",
        "todayTotalTokens":500,"todayPrompts":900,"hasPromptStats":false,
        "recentDays":[{"date":"2025-01-01","messageCount":500}],
        "limits":[{"title":"Monthly","percent":0.1}]})");
    cards({"kimi|Kimi||Monthly,90,-1|",
           "summary|All agents||Week 14.5K tokens|Today 1.5K tokens"},
          "one token summary across providers, no model, busiest day, prompt or session pages");
    fs::remove_all(root / dir);
    fs::remove(root / shell);
    put(dir / "codex.json", R"({"id":"codex","todayPrompts":1,
        "recentDays":[{"date":"2025-01-01","messageCount":450}],"modelUsage":{"gpt-5.3":{"outputTokens":450}},
        "accounts":[{"id":"first","plan":"Pro"},{"id":"second","plan":"Plus"}]})");
    put(dir / "grok.json", R"({"id":"grok","limits":[{"percent":0.1}],"todaySessions":1,
        "recentDays":[{"date":"2024-12-31","messageCount":450}],"modelUsage":{"grok-4":{"outputTokens":450}}})");
    put(state / "order.json", R"(["codex/second","grok","codex"])");
    cards({"codex|Codex #2||Plan Plus|","grok|Grok||Limit,90,-1|","codex|Codex #1||Plan Pro|",
           "summary|All agents||Week 900 tokens|"},
          "account rank overrides provider rank; history counted once");
    fs::remove_all(root / dir);
    put(dir / "codex.json", R"({"id":"codex","limits":[{"percent":0.1}],"todayTotalTokens":9999})");
    put("Sync/.ignored.json", R"({"deviceId":"hidden","providers":{"codex":{"todayPrompts":200}}})");
    put("Sync/a.json", R"({"deviceId":"host-a","updatedAt":"2025-01-01T11:59:00Z","providers":{
        "codex":{"todayTotalTokens":50,"hasPromptStats":false,"todayPrompts":1},
        "fireworks":{"scope":"account","todayTotalTokens":300,"activeDates":["2024-12-31"],
        "recentDays":[{"date":"2024-12-25","messageCount":800},{"date":"2024-12-31","messageCount":10}]},
        "grok":{"todayTotalTokens":900,"todayPrompts":33}}})");
    put("Sync/b.json", R"({"deviceId":"host-b","updatedAt":"2025-01-01T11:59:00Z","providers":{
        "codex":{"todayTotalTokens":20,"todayPrompts":3},"fireworks":{"scope":"account","todayTotalTokens":200,
        "recentDays":[{"date":"2024-12-31","messageCount":20}],
        "limits":[{"percent":0.9}],"modelUsage":{"/home/private":{"inputTokens":4},"gpt-5.3":{"outputTokens":3}}}}})");
    put(shell, R"({"bar":{"layout":{"center":[{"id":"omarchy.agents","syncMode":"On",
        "syncDir":"~/Sync","providers":{"grok":{"enabled":false}}}]}}})");
    cards({"codex|Codex||Limit,90,-1|",
           "summary|All agents||Week 20 tokens|Today 370 tokens"},
          "synced stats replace local, account maximum, device sum, no remote limits or model paths");
    fs::remove_all(root / dir);
    fs::remove(root / shell);
    put(state / "local-models.json", R"(["secret-host/secret-recipe"])");
    put(".local/state/omarchy/agent-local/status.json", R"({"models":{"llama":{
        "kind":"text","name":"Llama 3","recipe":"llama","unit":"active","update":true}}})");
    put(".local/state/omarchy/agent-local/network.json", R"({"models":{"secret-host/secret-recipe":{
        "kind":"text","host":"secret-host","name":"Gemma 4","recipe":"secret-recipe",
        "unit":"active","paired":true}}})");
    put(dir / "fireworks.json", R"({"id":"fireworks","spend":{"amount":78,"cap":100}})");
    cards(Json::array(), "local, paired and spend-only records leave Agents empty");
    fs::remove_all(root / dir);
    put(dir / "codex.json", R"({"id":"codex","limits":[{"title":"Weekly","percent":0.5}],
        "balance":{"remaining":12.5,"funded":30},"tierLabel":"Plus"})");
    cards({"codex|Codex|Plus|Weekly,50,-1|","codex|Codex|Plus|Balance $12.50|Funded $30.00"},
          "a single allowance does not separate balance from funded");
    fs::remove_all(root / dir);
    put(state / "order.json", R"(["codex","claude"])");
    put(dir / "codex.json", R"({"id":"codex","limits":[{"title":"Mirror","percent":0}],
        "spend":{"amount":45,"cap":100},"accounts":[
        {"id":"one","active":true,"plan":"Pro","limits":[{"title":"Session","percent":0.2},{"title":"Weekly","percent":0.3}]},
        {"id":"two","plan":"Plus","limits":[{"title":"Session","percent":0.4},{"title":"Weekly","percent":0.5}]}]})");
    put(dir / "claude.json", R"({"id":"claude","tierLabel":"Pro",
        "limits":[{"title":"Session","percent":0.6},{"title":"Weekly","percent":0.7}]})");
    cards({"codex|Codex #1*|Pro|Session,80,-1|Weekly,70,-1",
           "codex|Codex #2|Plus|Session,60,-1|Weekly,50,-1",
           "claude|Claude|Pro|Session,40,-1|Weekly,30,-1"},
          "two accounts and a second provider: no mirrored limits, repeated spend or local models");
    fs::remove_all(root / dir);
    put(dir / "fireworks.json", R"({"id":"fireworks","spend":{"amount":78},"todayTotalTokens":1200})");
    cards({"summary|All agents||Today 1.2K tokens|"}, "spend qualifies for token totals without a spending page");
    unsetenv("XDG_STATE_HOME");
}

void systemStats() {
    check("system", clear, "missing procfs");
    put("proc/stat", "cpu  10 5 5 80 0 0 0 0 3 2\n");
    put("proc-next/stat", "cpu  20 5 15 160 0 0 0 0 9 2\n");
    put("proc/meminfo", "MemTotal: 4000 kB\nMemFree: 100 kB\nMemAvailable: 1000 kB\n");
    put("sys/class/thermal/thermal_zone0/type", "wifi\n");
    put("sys/class/thermal/thermal_zone0/temp", "90000\n");
    put("proc/net/dev", "lo: 0 0 0 0 0 0 0 0 0\n eth0: 1024 0 0 0 0 0 0 0 1000\n");
    put("proc-next/net/dev", "lo: 9999 0 0 0 0 0 0 0 9999\n eth0: 2048 0 0 0 0 0 0 0 1512\n");
    Json stats = {{"cpu", 20}, {"ram", 75}, {"temp", -1}, {"down", 4}, {"up", 2}};
    check("system", stats, "counter deltas, available memory, no unrelated sensor or loopback");
    put("sys/class/hwmon/hwmon0/name", "k10temp\n");
    put("sys/class/hwmon/hwmon0/temp1_input", "54600\n");
    put("proc-next/net/dev", "eth0: 12 0 0 0 0 0 0 0 0\n");
    stats.update({{"temp", 55}, {"down", -1}, {"up", -1}});
    check("system", stats, "hwmon fallback and reset network counters");
    put("sys/class/thermal/thermal_zone1/type", "x86_pkg_temp\n");
    put("sys/class/thermal/thermal_zone1/temp", "43500\n");
    stats["temp"] = 44;
    check("system", stats, "CPU package temperature");
    put("proc/meminfo", "MemTotal: 4000 kB\n");
    check("system", clear, "no available memory reading");
}

void weather() {
    const fs::path pin = ".local/state/omarchy/settings/weather.json";
    const fs::path cache = ".cache/omavibetv";
    put("open-meteo.json", R"({"utc_offset_seconds":43200,"latitude":12,"longitude":170,
        "current":{"time":"2025-01-02T00:00","temperature_2m":1.5,"weather_code":2,"is_day":0},
        "daily":{"time":["2025-01-02","2025-01-03","2025-01-04"],"weather_code":[2,45,95],
                 "temperature_2m_min":[-2.5,0,1],"temperature_2m_max":[5,8,10]}})");
    put("geo.json", R"({"name":"Example","latitude":"13.5","longitude":"171","country":"US"})");
    check("weather", clear, "no IP lookup without a pin");
    bool needsPin = false;
    telemetry("weather", &needsPin);
    require(needsPin, "missing_pin");
    put(pin, R"({"name":"Example","latitude":91,"longitude":0})");
    check("weather", clear, "invalid pin");
    require(telemetry("weather", &needsPin, true).value("clear",false) && needsPin, "invalid saved pin never uses IP");
    require(!fs::exists(root / cache), "no forecast cached without valid coordinates");
    fs::remove(root / pin);
    auto detected = telemetry("weather", &needsPin, true);
    require(!needsPin && detected.at("place") == "Example" && detected.at("unit") == "F" &&
            detected.at("op") == "weather" && detected.size() == 9 && detected.at("night") == true &&
            detected.at("weekday") == 4 && !fs::exists(root / pin), "opt-in automatic weather");
    require(!fs::exists(root / cache), "automatic forecast stays in memory");
    check("weather", clear, "disabled auto cannot replay location");
    put("geo.json", R"({"name":"Example","latitude":null,"longitude":171})");
    require(telemetry("weather", &needsPin, true).value("clear",false) && !needsPin, "invalid auto lookup");
    put(pin, R"({"name":"München\"\\\nTest","latitude":12,"longitude":170,"country":"US"})");
    Json imperial = {{"place", "Munchen Test"}, {"now", 35}, {"code", 2}, {"unit", "F"},
                     {"weekday", 4}, {"night", true}, {"forecast", "28,41,2,32,46,45,34,50,95"}};
    check("weather", imperial, "place sanitization, country units and forecast in pinned timezone");
    require(telemetry("weather", &needsPin, true).at("place") == "Munchen Test", "saved city wins");
    require(!fs::exists(root / cache), "saved city forecast stays in memory");
    telemetry("weather", &needsPin);
    require(!needsPin, "valid_pin");
    put(".config/omarchy/shell.json", R"({"bar":{"layout":{"centerEnd":[{"id":"omarchy.weather","unit":"metric"}]}}})");
    check("weather", {{"place", "Munchen Test"}, {"now", 2}, {"code", 2}, {"unit", "C"},
                      {"weekday", 4}, {"night", true}, {"forecast", "-2,5,2,0,8,45,1,10,95"}}, "widget overrides country units");
    fs::remove(root / ".config/omarchy/shell.json");
    put(pin, R"({"name":"1234567890123456789012345","latitude":12,"longitude":170})");
    imperial["place"] = "123456789012345678901234";
    setenv("LC_MEASUREMENT", "en_US.UTF-8", 1);
    check("weather", imperial, "measurement locale fallback and place length limit");
    const auto report = Json::parse(std::ifstream(root / "open-meteo.json"));
    auto updated = report;
    updated["current"]["is_day"] = 2;
    put("open-meteo.json", updated.dump());
    check("weather", clear, "invalid day/night flag");
    updated["current"]["is_day"] = 1;
    imperial["night"] = false;
    updated["current"]["temperature_2m"] = 10;
    put("open-meteo.json", updated.dump());
    imperial["now"] = 50;
    check("weather", imperial, "next refresh uses the new observation immediately");
    fs::remove(root / "open-meteo.json");
    check("weather", clear, "offline refresh never replays the previous report");
    require(!fs::exists(root / cache), "no weather directory after repeated refreshes");
    auto invalid = report;
    invalid["daily"]["temperature_2m_max"][1] = nullptr;
    put("open-meteo.json", invalid.dump());
    check("weather", clear, "partial forecast");
    invalid = report;
    invalid["daily"]["time"][0] = "2025-01-01";
    put("open-meteo.json", invalid.dump());
    check("weather", clear, "yesterday's forecast");
    invalid = report;
    invalid["current"]["time"] = "2025-01-01T22:00";
    put("open-meteo.json", invalid.dump());
    check("weather", clear, "obsolete observation");
}
} // namespace

int main(int argc, char** argv) try {
    emitAgents = argc == 2 && std::string_view(argv[1]) == "--agents-native";
    char dir[] = "telemetry-XXXXXX";
    tv::require(mkdtemp(dir), "temporary fixture directory");
    root = tv::fs::absolute(dir);
    tv::require(!setenv("HOME", root.c_str(), 1) && !setenv("TEST_TELEMETRY_ROOT", root.c_str(), 1),
                "fixture root");
    for (auto key : {"XDG_STATE_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "LC_ALL", "LC_MEASUREMENT"})
        unsetenv(key);
    setenv("LANG", "de_DE.UTF-8", 1);
    agents();
    if (!emitAgents) {
        systemStats();
        weather();
    }
    tv::fs::remove_all(root);
} catch (const std::exception& e) {
    std::fprintf(stderr, "telemetry: %s\n", e.what());
    return 1;
}
