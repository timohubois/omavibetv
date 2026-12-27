#include "agents.hpp"

#include <glib.h>
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <map>
#include <vector>

namespace tv {
namespace {
using Strings = std::vector<std::string>;

// Treat each optional field independently. One bad window or account must not
// hide the rest of the panel.
const Json& field(const Json& item, std::string_view key) {
    static const Json missing;
    auto it = item.find(key);
    return it == item.end() ? missing : *it;
}

std::string text(const Json& item, std::string_view key) {
    const auto& value = field(item, key);
    return value.is_string() ? value.get<std::string>() : "";
}

std::string trim(std::string value) {
    auto first = value.find_first_not_of(" \t\r\n");
    return first == value.npos ? "" : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

// The panel also accepts numbers serialized as strings.
double numeric(const Json& value, double fallback = 0) {
    double n;
    if (value.is_number()) n = value.get<double>();
    else if (value.is_string()) {
        auto str = trim(value.get<std::string>());
        char* end;
        n = g_ascii_strtod(str.c_str(), &end);
        if (end != str.data() + str.size()) return fallback;
    } else return fallback;
    return n >= 0 && n <= 1e15 ? n : fallback;
}

double number(const Json& item, const char* key, double fallback = 0) {
    return numeric(field(item, key), fallback);
}

// Only use dedicated display fields, never an account label, file stem,
// device name, raw status/help or custom provider id. Reject unsafe strings
// whole rather than leaking the first few characters of an address or path.
std::string display(std::string value, const std::string& fallback = {}) {
    if (value.empty() || value.size() > 48 || !g_ascii_isalnum(value.front()) ||
        std::none_of(value.begin(), value.end(), [](char c) { return g_ascii_isalpha(c); })) return fallback;
    for (size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (g_ascii_isalnum(c) || c == ' ' || c == '+' || c == '-' || c == '(' || c == ')') continue;
        if (c == '.' && i > 0 && i + 1 < value.size() &&
            g_ascii_isdigit(value[i - 1]) && g_ascii_isdigit(value[i + 1])) continue;
        return fallback;
    }
    return value;
}

struct Provider {
    std::string logo, name;
};

Provider provider(const std::string& id, const std::string& name) {
    static const std::map<std::string, std::string> names = {
        {"claude", "Claude"}, {"codex", "Codex"}, {"grok", "Grok"}, {"kimi", "Kimi"},
        {"cursor", "Cursor"}, {"grokbot", "Grok Bot"}, {"copilot", "GitHub Copilot"},
        {"muse", "Muse"}, {"agy", "Gemini"}, {"kimchi", "Kimchi"}, {"hermes", "Hermes"},
        {"devin", "Devin"}, {"vibe", "Mistral Vibe"}, {"qwen", "Qwen Code"},
        {"opencode", "OpenCode"}, {"zai", "Z.ai"}, {"ollama", "Ollama Cloud"},
        {"minimax", "MiniMax"}, {"openrouter", "OpenRouter"}, {"deepseek", "DeepSeek"},
        {"fireworks", "Fireworks"}, {"synthetic", "Synthetic"}, {"local", "Local models"}
    };
    if (auto it = names.find(id); it != names.end()) return {id, it->second};
    return {"agent", name == id ? "Agent" : display(name, "Agent")};
}

std::string decimal(double value, const char* format) {
    char buf[G_ASCII_DTOSTR_BUF_SIZE];
    return g_ascii_formatd(buf, sizeof(buf), format, value);
}

std::string compact(double n) {
    if (n < 1000) return decimal(n, "%.0f");
    for (auto unit : {"K", "M", "B", "T"}) {
        n /= 1000;
        if (n < 1000) return decimal(n, "%.1f") + unit;
    }
    return ">999T";
}

// Panel.qml windowTitle: a collector's explicit title wins, even if a model
// name contains a duration. Only infer clocks from untitled labels.
std::string windowTitle(const Json& window) {
    auto title = text(window, "title");
    if (!title.empty()) return title;
    auto label = text(window, "label");
    auto lower = label;
    for (auto& c : lower) c = g_ascii_tolower(c);
    if (lower.find("month") != lower.npos) return "Monthly";
    for (auto word : {"week", "7-day", "seven", "30-day"})
        if (lower.find(word) != lower.npos) return "Weekly";
    if (lower.find("session") != lower.npos ||
        g_regex_match_simple(R"(\d+\s*-?\s*(h(our)?|m(in(ute)?s?)?)\b)", lower.c_str(), {}, {}))
        return "Session";
    auto open = label.find('('), close = label.rfind(')');
    if (close != label.npos && open < close)
        label = trim(label.substr(0, open)) + trim(label.substr(close + 1));
    return trim(label);
}

std::string scope(const std::string& title) {
    for (std::string span : {" Session", " Weekly", " Monthly"})
        if (title.size() > span.size() && title.ends_with(span)) return span.substr(1);
    return "";
}

std::string label(std::string title) {
    if (title == "Session (5-hour)") return "Session";
    if (title == "Weekly (7-day)") return "Weekly";
    if (title == "Monthly allowance (est.)") return "~Monthly";
    if (title == "Monthly allowance") return "Monthly";
    if (title == "Rolling (5h)") return "Rolling 5h";
    if (title == "Free tool calls") return "Free tools";
    if (title == "Subscription requests") return "Requests";
    if (title == "Claude/GPT") return "Claude+GPT";
    if (auto span = scope(title); !span.empty()) {
        title.resize(title.size() - span.size() - 1);
        if (title == "Claude/GPT") return std::string("Claude+GPT") + span[0];
        if (title == "Auto models") title = "Auto";
        if (title == "Named models") title = "Named";
        if (title.starts_with("On-demand $")) title = "On-demand";
        return display(title, "Model").substr(0, 9) + " " + span[0];
    }
    return display(title, "Limit").substr(0, 11);
}

// Panel.qml displayWindows groups by title, not timestamp or input order.
// A reset applies to each allowance independently, even on a stale reading.
Strings windows(const Json& limits, std::time_t now) {
    struct Window {
        std::string title;
        long left;
        std::time_t seconds;
        std::string row() const {
            return label(title) + "," + std::to_string(left) + "," + std::to_string(seconds);
        }
    };
    Strings rows;
    if (!limits.is_array()) return rows;
    std::map<std::string, size_t> bases;
    std::vector<Window> scoped;
    for (const auto& limit : limits) {
        double used = number(limit, "percent", -1);
        if (used < 0) continue;
        auto reset = timestamp(text(limit, "resetsAt"));
        if (reset && reset <= now) used = 0;
        // Keep integer telemetry on the same side of the native 90% alarm
        // as the unrounded window (e.g. 89.9% is not yet a warning).
        const long rounded = std::lround(std::min(used, 1.0) * 100);
        Window w{windowTitle(limit), 100 - (used < 0.9 ? std::min(rounded, 89L) : rounded),
                 reset > now && reset - now <= INT_MAX ? reset - now : -1};
        if (!scope(w.title).empty()) scoped.push_back(w);
        else {
            bases[w.title] = rows.size();
            rows.push_back(w.row());
        }
    }
    // The wire has room for one tick per meter. Keep the first native tick
    // and name all allowances in text when several share that clock.
    std::map<size_t, std::vector<Window>> markers;
    for (const auto& w : scoped) {
        auto it = bases.find(scope(w.title));
        if (it == bases.end()) rows.push_back(w.row());
        else markers[it->second].push_back(w);
    }
    for (const auto& [index, ticks] : markers) {
        rows[index] += "," + std::to_string(ticks.front().left);
        if (ticks.size() > 1) for (const auto& tick : ticks)
            rows.push_back(label(tick.title) + " " + std::to_string(100 - tick.left) + "% used");
    }
    return rows;
}

// Keep prepaid credit separate from spending totals, which stay on the desktop.
Strings balance(const Json& record) {
    Strings rows;
    const auto& ledger = field(record, "balance");
    double amount = number(ledger, "remaining", -1);
    if (amount < 0) return rows;
    auto currency = text(ledger, "currency");
    for (auto& c : currency) c = g_ascii_toupper(c);
    if (currency.empty() || currency == "USD") currency = "$";
    else if (currency.size() != 3 || !std::all_of(currency.begin(), currency.end(),
                 [](char c) { return g_ascii_isupper(c); })) currency = "";
    auto add = [&](std::string what, double n) {
        if (field(ledger, "estimated") == true) what += "~";
        rows.push_back(what + currency + (n < 1e6 ? decimal(n, "%.2f") : compact(n)));
    };
    add("Balance ", amount);
    if (double funded = number(ledger, "funded")) add("Funded ", funded);
    return rows;
}

void addCards(Json& cards, const Provider& p, const std::string& note, const Strings& rows) {
    // All fields are printable ASCII. At most 10 + 15 + 8 + 4 separators
    // and two 30-byte rows fit the device's 100-byte buffer including NUL.
    auto prefix = p.logo + "|" + p.name.substr(0, 15) + "|" + note + "|";
    for (size_t i = 0; i < rows.size(); i += 2)
        cards.push_back(prefix + rows[i] + "|" + (i + 1 < rows.size() ? rows[i + 1] : ""));
}

// Expand accounts only when there are several. The top-level limits mirror
// the active account and must not also appear as a separate subscription.
void subscription(Json& cards, Provider p, const Json& data, const Strings& ledger,
                  std::time_t now, size_t ordinal = 0) {
    auto rows = windows(field(data, "limits"), now);
    const auto& credits = field(data, "resetCredits");
    Strings details;
    if (double count = number(credits, "available"); !rows.empty() && count >= 1) {
        auto expires = timestamp(text(credits, "nextExpiresAt")) - now;
        auto row = "Free resets " + compact(count);
        if (expires > 0 && expires <= 999 * 3600) row += " (" + std::to_string((expires + 3599) / 3600) + "h)";
        details.push_back(row.substr(0, 26));
    }
    auto plan = display(text(data, ordinal ? "plan" : "tierLabel"));
    if (!plan.empty()) plan.front() = g_ascii_toupper(plan.front());
    auto status = text(data, "usageStatusText");
    if (status == "Waiting for auth" || status == "Sign-in expired" || status == "Limits paused" ||
        status == "Out of credits" || status == "Balance unavailable") details.push_back(status);
    // Only the collector knows whether an attempted refresh failed.
    bool stale = field(data, ordinal ? "stale" : "limitsStale") == true;
    if (ordinal) {
        auto suffix = " #" + std::to_string(ordinal) + (field(data, "active") == true ? "*" : "");
        p.name = p.name.substr(0, 15 - suffix.size()) + suffix;
    }
    if (!plan.empty() && (stale || plan.size() > 8 || (rows.empty() && ledger.empty() && details.empty()))) {
        details.push_back("Plan " + plan.substr(0, 21));
        plan.clear();
    }
    // A lone meter must not split a balance/funded pair.
    // An empty account still contributes to totals, not a placeholder page.
    const auto note = stale ? "Stale" : plan;
    addCards(cards, p, note, rows);
    addCards(cards, p, note, ledger);
    addCards(cards, p, note, details);
}

using Week = std::array<std::string, 7>;
Week recentDates(std::time_t now) {
    Week dates;
    std::tm local{};
    localtime_r(&now, &local);
    local.tm_hour = 12;
    for (auto& date : dates) {
        char buf[11];
        local.tm_isdst = -1;
        std::mktime(&local);
        std::strftime(buf, sizeof(buf), "%F", &local);
        date = buf;
        --local.tm_mday;
    }
    return dates;
}

struct Stats {
    double today = 0;
    bool hasHistory = false;
    std::map<std::string, double> days;

    // Only synced history is rebucketed into the last seven local dates.
    // Device stats add; account-scoped counters are replicas. The presence
    // of any active date suffices: the panel never displays all-time totals.
    void merge(const Json& record, const Week* dates = nullptr) {
        bool global = dates && field(record, "scope") == "account";
        auto combine = [global](double& dest, double n) { dest = global ? std::max(dest, n) : dest + n; };
        combine(today, std::round(number(record, "todayTotalTokens")));
        const auto& active = field(record, "activeDates");
        hasHistory |= std::round(number(record, "todayPrompts")) || std::round(number(record, "todaySessions")) ||
                      std::round(number(record, "totalPrompts")) ||
                      std::round(number(record, "totalSessions")) || std::round(number(record, "activeDays")) ||
                      (dates && active.is_array() && !active.empty());

        const auto& recent = field(record, "recentDays");
        if (recent.is_array()) for (const auto& day : recent) {
            auto date = text(day, "date");
            if (dates && std::find(dates->begin(), dates->end(), date) == dates->end()) continue;
            auto tokens = number(day, "messageCount");
            combine(days[date], dates ? std::round(tokens) : tokens);
        }
    }
};

// One summary card, regardless of the number of providers or models.
struct Summary {
    double week = 0, today = 0;

    void add(const Stats& stats) {
        today += stats.today;
        for (const auto& [date, tokens] : stats.days) week += tokens;
    }

    void append(Json& cards) const {
        Strings rows;
        auto count = [&](std::string span, double n) {
            if (n > 0) rows.push_back(span + " " + compact(n) + " token" + (n == 1 ? "" : "s"));
        };
        count("Week", week);
        count("Today", today);
        addCards(cards, {"summary", "All agents"}, "", rows);
    }
};

// Omarchy discovers *.json at depth one. Don't follow links or open FIFOs
// from a synced folder.
Strings files(const fs::path& dir, bool sync = false) {
    Strings result;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& path = it->path();
        auto name = path.filename().string();
        if (sync && name.starts_with('.')) continue; // shell *.json glob
        if (path.extension() == ".json" && fs::is_regular_file(it->symlink_status(ec)))
            result.push_back(sync ? name : path.stem().string());
    }
    // applyAgentListing sorts the stems, whereas the sync glob sorts filenames.
    std::sort(result.begin(), result.end());
    for (auto& name : result) name = (dir / (sync ? name : name + ".json")).string();
    return result;
}

Json widgetSettings(const fs::path& home) {
    auto shell = readTelemetryFile(home / ".config/omarchy/shell.json");
    for (const auto& group : field(field(shell, "bar"), "layout"))
        for (const auto& widget : group)
            if (field(widget, "id") == "omarchy.agents") return widget;
    return Json::object();
}

bool enabled(const Json& widget, const std::string& id) {
    return !id.empty() && field(field(field(widget, "providers"), id), "enabled") != false;
}

std::map<std::string, Stats> snapshots(const fs::path& home, const Json& widget, const Week& dates) {
    std::map<std::string, Stats> result;
    auto setting = field(widget, "syncMode").is_null() ? "syncEnabled" : "syncMode";
    auto mode = trim(text(widget, setting));
    for (auto& c : mode) c = g_ascii_tolower(c);
    auto dir = trim(text(widget, "syncDir"));
    if (dir.empty() || dir == "~" || dir.find('\0') != dir.npos) return result;
    if (mode != "on" && mode != "enabled" && mode != "true" && mode != "yes" && mode != "1" &&
        field(widget, setting) != true && field(widget, setting) != 1) return result;
    if (dir.starts_with("~/")) dir.erase(0, 2);
    if (dir.starts_with("$HOME/")) dir.erase(0, 6);
    auto folder = (home / dir).lexically_normal();
    if (folder == home || folder == folder.root_path()) return result;
    for (const auto& path : files(folder, true)) {
        const auto snapshot = readTelemetryFile(path);
        const auto& providers = field(snapshot, "providers");
        if (!providers.is_object()) continue;
        for (const auto& [id, data] : providers.items())
            if (enabled(widget, id) && data.is_object()) result[id].merge(data, &dates);
    }
    return result;
}

// Keep order keys (which can include emails and hostnames) separate from
// the rendered cards. A custom ordering for a line beats the provider rank.
struct Panel {
    std::map<std::string, size_t> order;
    std::multimap<size_t, Json> lines;

    size_t rank(const std::string& id) const {
        auto it = order.find(id);
        return it == order.end() ? order.size() : it->second;
    }

    Json& line(const std::string& id, const std::string& key = {}) {
        auto index = key.empty() ? order.size() : rank(id + "/" + key);
        return lines.emplace(index == order.size() ? rank(id) : index, Json::array())->second;
    }
};

} // namespace

Json agentCards(const fs::path& home, const fs::path& state, std::time_t now) {
    auto dir = state / "omarchy/agents";
    auto widget = widgetSettings(home);
    auto synced = snapshots(home, widget, recentDates(now));
    Panel panel;
    auto order = readTelemetryFile(dir / "order.json");
    if (order.is_array()) for (const auto& key : order)
        if (key.is_string()) panel.order.emplace(key.get<std::string>(), panel.order.size());

    Summary aggregate;
    for (const auto& path : files(dir / "usage")) {
        const auto record = readTelemetryFile(path);
        auto id = text(record, "id");
        if (!enabled(widget, id)) continue;

        // Native snapshots already include this device: replace, don't add,
        // its local history. Limits, balances and accounts always stay local.
        auto remote = synced.find(id);
        bool ready = field(record, "ready") == true || remote != synced.end();
        Stats stats;
        if (remote != synced.end()) {
            stats = std::move(remote->second);
            synced.erase(remote);
        } else stats.merge(record);

        // Main.qml has two gates. History can qualify for the summary, but
        // neither history nor a sign-in message creates a subscription line.
        const auto& limits = field(record, "limits");
        const auto& accounts = field(record, "accounts");
        auto ledger = balance(record);
        bool plan = !text(record, "tierLabel").empty();
        bool subscriptionData = (limits.is_array() && !limits.empty()) ||
                                (accounts.is_array() && !accounts.empty()) || !ledger.empty();
        // Spend can qualify a provider for native token totals, not a TV page.
        const bool hasSpend = number(field(record, "spend"), "amount", -1) >= 0;
        if (!stats.hasHistory && !subscriptionData && !hasSpend && !(ready && plan)) continue;
        aggregate.add(stats);
        if (!subscriptionData && !plan) continue;

        auto p = provider(id, text(record, "name"));
        if (accounts.is_array() && accounts.size() > 1) {
            size_t ordinal = 0;
            for (const auto& account : accounts) {
                if (!account.is_object()) continue;
                auto key = text(account, "email");
                if (key.empty()) key = text(account, "id");
                subscription(panel.line(id, key), p, account, ledger, now, ++ordinal);
            }
        } else subscription(panel.line(id), p, record, ledger, now);
    }
    for (const auto& [id, stats] : synced)
        if (stats.hasHistory) aggregate.add(stats);
    Json result = Json::array();
    for (const auto& [rank, line] : panel.lines)
        result.insert(result.end(), line.begin(), line.end());
    aggregate.append(result);
    return result;
}
} // namespace tv
