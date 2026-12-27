#include "views.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

namespace tv {
namespace {
constexpr uint32_t batchLifetime = 20000, hostLifetime = 90000, weatherLifetime = 3 * 3600000;

bool integer(JsonVariantConst field, int low, int high) {
    return field.is<int>() && field.as<int>() >= low && field.as<int>() <= high;
}

// Count up to N signed decimal fields. Reject malformed or extra fields.
template <size_t N> size_t numbers(JsonString value, int (&out)[N]) {
    const char* p = value.c_str();
    if (!p) return 0;
    const char* end = p + value.size();
    for (size_t i = 0; i < N; ++i) {
        if (i && *p++ != ',') return 0;
        const bool negative = p != end && *p == '-';
        if (negative) ++p;
        if (p == end || *p < '0' || *p > '9') return 0;
        int n = 0;
        while (p != end && *p >= '0' && *p <= '9') {
            int digit = *p++ - '0';
            if (n > (INT_MAX - digit) / 10) return 0;
            n = n * 10 + digit;
        }
        out[i] = negative ? -n : n;
        if (p == end) return i + 1;
    }
    return 0;
}

bool row(char* field, Views::Row& out, int8_t& modelLeft) {
    char* comma = strchr(field, ',');
    if (comma) {
        *comma++ = 0;
        int n[3];
        const size_t count = numbers(JsonString(comma), n);
        if (!*field || strlen(field) > 11 || count < 2 ||
            n[0] < 0 || n[0] > 100 || n[1] < -1 || n[1] == 0) return false;
        if (count == 3) {
            if (n[2] < 0 || n[2] > 100) return false;
            modelLeft = n[2];
        }
        out.left = n[0];
        out.reset = n[1];
    }
    if (strlen(field) >= sizeof(out.label)) return false;
    strcpy(out.label, field);
    return true;
}

bool agent(JsonVariantConst field, Views::Agent& out) {
    auto value = field.as<JsonString>();
    char text[100];
    if (!value.size() || value.size() >= sizeof(text)) return false;
    char* fields[5] = {text};
    size_t index = 0;
    for (size_t i = 0; i < value.size(); ++i) {
        const char c = value.c_str()[i];
        if (c < 32 || c > 126 || strchr("@{}\\\"", c)) return false;
        if (c == '|') {
            if (++index >= 5) return false;
            fields[index] = text + i + 1;
        }
        text[i] = c == '|' ? 0 : c;
    }
    text[value.size()] = 0;
    if (index != 4 || !*text || strlen(text) > 16 ||
        text[strspn(text, "abcdefghijklmnopqrstuvwxyz0123456789_-")] ||
        !*fields[1] || strlen(fields[1]) >= sizeof(out.name) ||
        strlen(fields[2]) >= sizeof(out.note) || !*fields[3] ||
        !row(fields[3], out.rows[0], out.modelLeft[0]) ||
        !row(fields[4], out.rows[1], out.modelLeft[1])) return false;
    out.icon = agentIcon(text);
    strcpy(out.name, fields[1]);
    strcpy(out.note, fields[2]);
    return true;
}

bool forecast(JsonObjectConst doc, Views::Weather& out) {
    const auto place = doc["place"].as<JsonString>();
    const auto unit = doc["unit"].as<JsonString>();
    int n[9];
    if (doc.containsKey("weekday")) {
        if (!integer(doc["weekday"], 0, 6)) return false;
        out.weekday = doc["weekday"];
    }
    if (doc.containsKey("night")) {
        if (!doc["night"].is<bool>()) return false;
        out.night = doc["night"];
    }
    if (doc.size() != size_t(7 + doc.containsKey("weekday") + doc.containsKey("night")) ||
        !place.size() || place.size() >= sizeof(out.place) ||
        unit.size() != 1 || (unit != "C" && unit != "F") ||
        !integer(doc["now"], -150, 150) || !integer(doc["code"], 0, 99) ||
        numbers(doc["forecast"].as<JsonString>(), n) != 9) return false;
    bool named = false;
    for (size_t i = 0; i < place.size(); ++i) {
        char c = place.c_str()[i];
        if (c < 32 || c > 126) return false;
        if (c != ' ') named = true;
    }
    if (!named) return false;
    memcpy(out.place, place.c_str(), place.size());
    out.place[place.size()] = 0;
    out.unit = *unit.c_str();
    out.now = doc["now"];
    out.code = doc["code"];
    for (int i = 0; i < 3; ++i) {
        const auto day = Views::Weather::Day{n[i * 3], n[i * 3 + 1], n[i * 3 + 2]};
        if (day.low < -150 || day.low > day.high || day.high > 150 || day.code < 0 || day.code > 99)
            return false;
        out.forecast[i] = day;
    }
    return true;
}
} // namespace

bool WorkspacePrefs::valid(uint8_t target) const {
    constexpr uint8_t masks[] = {7, 3, 7, 3};
    return target >= 1 && target <= 4 && layout <= 2 && visible &&
           !(visible & ~masks[target - 1]) &&
           (!interval || interval == 5 || interval == 10 || interval == 15 || interval == 30);
}

// Filter each row before pairing. Older desktops can send a meter and a
// balance together, and scoped allowances may be plain percentage text.
uint8_t Views::pagesFor(const Agent& a, Page (&pages)[2]) const {
    const auto& setting = prefs[1];
    uint8_t size = 0;
    for (uint8_t i = 0; i < 2; ++i) {
        const auto& row = a.rows[i];
        const char* label = row.label;
        if (!*label || !strcmp(label, "Usage unavailable") || !strcmp(label, "Custom model") ||
            !strcmp(label, "Top Custom model")) continue;
        const auto length = strlen(label);
        const uint8_t kind = row.left >= 0 || (length > 6 && !strcmp(label + length - 6, "% used")) ? 0 : 1;
        if (setting.visible & (1 << kind)) pages[size++] = {kind, i, &a, false};
    }
    if (size == 2 && pages[0].kind == pages[1].kind &&
        (setting.layout == 2 || (!setting.layout && a.fitsPair()))) {
        pages[0].duo = true;
        return 1;
    }
    return size;
}

namespace {
// Non-secret matching keys. The ordinal alone isn't stable across provider
// refreshes. Hash only the public display subject and the metric's label.
uint32_t mix(uint32_t key, uint32_t part) {
    return (key ^ part) * 16777619u;
}
uint32_t labelKey(const char* label) {
    uint32_t value = 2166136261u;
    while (*label && *label != '*') value = mix(value, uint8_t(*label++));
    return value | 1;
}

constexpr Bookmark clockPage{1,1};
Bookmark identify(uint8_t target, const Views::Page& p, bool second = false) {
    if (p.agent) {
        const auto& row = p.agent->rows[second ? 1 : p.row];
        char title[27];
        row.title(title);
        return {labelKey(p.agent->name), mix(labelKey(title), row.left >= 0)};
    }
    // CPU + memory and download + upload share a page outside Focus.
    if (target == 3)
        return {3, unsigned(1 + p.kind + p.row + second)};
    return {target, unsigned(1 + p.kind)};
}
bool paired(uint8_t target, const Views::Page& p) {
    return p.duo && (target == 2 || target == 3);
}
} // namespace

// Resolve both the list revision and the remembered position in a single
// traversal, including both halves of a combined view. A temporary fallback
// never overwrites the original bookmark.
struct Views::Scan {
    Bookmark wanted;
    int previous, exact = -1, subject = -1;
    uint32_t signature = 2166136261u;
    void inspect(uint8_t target, const Page& p, int index) {
        const auto first = identify(target, p);
        signature = mix(mix(signature, first.subject), first.reading);
        const auto other = paired(target, p) ? identify(target, p, true).reading : 0;
        signature = mix(signature, other);
        if (!wanted.subject || first.subject != wanted.subject) return;
        if (subject < 0 && p.agent) subject = index;
        if ((exact < 0 || index == previous) &&
            (wanted.reading == first.reading || (other && wanted.reading == other))) exact = index;
    }
};

// Enumerate on demand rather than retaining another bank of page descriptions.
// The same traversal counts, renders and selects, including after a feed expires.
uint8_t Views::enumerate(uint8_t target, Page* selected, int index, Scan* scan) const {
    if (index < 0) index = indices[target - 1];
    const auto& setting = prefs[target - 1];
    const uint8_t visible = setting.visible;
    const bool focus = setting.layout == 1, duo = setting.layout == 2;
    uint8_t total = 0;
    auto add = [&](uint8_t kind, uint8_t row = 0, const Agent* a = nullptr, bool combined = false) {
        const Page page{kind, row, a, combined};
        if (selected && index == total) *selected = page;
        if (scan) scan->inspect(target, page, total);
        ++total;
    };
    if (target == 1) {
        // Auto normally uses the clock alone as a fallback. Duo can also
        // include it as a separate page after the summaries.
        if (!focus && (visible & 2)) {
            for (int i = 0; i < 2; ++i)
                if (auto* a = overview(i)) add(1, 0, a, true);
        }
        if (!focus && (visible & 4) && hasWeather()) add(2, 0, nullptr, true);
        // Keep an explicitly chosen standalone clock when summaries arrive.
        const auto held = navigation.selected[0];
        if (!total || (duo && (visible & 1)) ||
            (!setting.layout && held.subject == clockPage.subject && held.reading == clockPage.reading)) add(0);
    } else if (target == 2) {
        for (int i = 0; i < count; ++i) {
            Page pages[2];
            const auto n = pagesFor(cards[active][i], pages);
            for (int j = 0; j < n; ++j) {
                const auto& page = pages[j];
                add(page.kind, page.row, page.agent, page.duo);
            }
            if (!scan && selected && total > index) break;
        }
    } else if (target == 3 && (mask & 4)) {
        const bool pair = !focus && (visible & 3) == 3;
        if (visible & 1) add(0, 0, nullptr, pair);
        if ((visible & 2) && !pair) add(1);
        if (visible & 4) {
            const bool both = !focus && system.down >= 0 && system.up >= 0;
            if (system.down >= 0) add(2, 0, nullptr, both);
            if (system.up >= 0 && !both) add(2, 1);
        }
    } else if (target == 4 && hasWeather()) {
        if (visible & 1) add(0, 0, nullptr, duo || (!focus && weather.fitsHighLow()));
        if (visible & 2) add(1);
    }
    return total;
}

Views::Page Views::current() const {
    Page page;
    enumerate(workspace, &page);
    return page;
}

uint32_t Views::viewToken(uint8_t target) const {
    // A boot-specific revision, not an access token or a persistent identifier.
    return 1 + ((tokenSeed + 4 * versions[target - 1] + target) % 0x7fffffffu);
}

bool Views::validPage(uint8_t target, uint8_t page, uint32_t token) const {
    return target >= 1 && target <= 4 && page && page <= counts[target - 1] && token == viewToken(target);
}

bool Views::title(uint8_t target, uint8_t page, Title& out) const {
    if (target < 1 || target > 4 || !page || page > counts[target - 1]) return false;
    Page p;
    enumerate(target, &p, page - 1);
    if (p.agent) {
        char first[27], second[27]{};
        p.agent->rows[p.row].title(first);
        if (paired(target, p)) p.agent->rows[1].title(second);
        snprintf(out, sizeof(out), "%.*s - %s", int(strcspn(p.agent->name, "*")), p.agent->name, first);
        if (*second && strlen(out) + 3 + strlen(second) < sizeof(out)) {
            strcat(out, " + ");
            strcat(out, second);
        }
        for (auto* c = out; *c; ++c)
            if (*c == '<' || *c == '>') *c = ' ';
    } else if (target == 1) strcpy(out, p.kind ? "Clock + Weather" : "Clock");
    else if (target == 4) strcpy(out, p.kind ? "Forecast" : "Current weather");
    else if (p.kind == 2) strcpy(out, p.duo ? "Network" : p.row ? "Upload" : "Download");
    else strcpy(out, p.duo ? "CPU + Memory" : p.kind ? "Memory" : "CPU");
    return true;
}

void Views::titles(uint8_t target, uint8_t start, char (&out)[1024]) const {
    // agent() rejects quotes, escapes and control characters at ingress.
    static_assert(12 * (sizeof(Title) + 3) + 16 <= sizeof(out));
    strcpy(out, "{\"titles\":[");
    Title name;
    for (int i = 0; i < 12 && title(target, start + i, name); ++i) {
        strcat(out, i ? ",\"" : "\"");
        strcat(out, name);
        strcat(out, "\"");
    }
    strcat(out, "]}");
}

Bookmark Views::bookmark(uint8_t target) const {
    if (!counts[target - 1]) return navigation.selected[target - 1];
    Page page;
    enumerate(target, &page);
    return identify(target, page);
}

void Views::restoreNavigation(const Navigation& saved) {
    navigation = saved;
    for (int i = 0; i < 4; ++i) cursors[i] = saved.selected[i];
    reconcile();
}

void Views::remember() {
    const auto i = workspace - 1;
    navigation.target = workspace;
    cursors[i] = navigation.selected[i] = bookmark(workspace);
    advanceOnReturn &= ~(1 << i);
    ++revisions[i];
    switched = now;
    if (workspace == 1) reconcile(); // A deliberate clock choice affects Auto.
}

uint8_t Views::agentPage() const {
    if (!count) return 0;
    Page page;
    enumerate(2, &page);
    return page.agent ? uint8_t((page.agent - cards[active]) / 2 + 1) : 1;
}

void Views::configure(uint8_t target, WorkspacePrefs settings) {
    if (!settings.valid(target)) return;
    auto& old = prefs[target - 1];
    const bool reset = old.layout != settings.layout || old.visible != settings.visible;
    if (!settings.interval && old.interval && counts[target - 1])
        navigation.selected[target - 1] = cursors[target - 1] = bookmark(target);
    if (reset) indices[target - 1] = 0;
    if (reset || !settings.interval) advanceOnReturn &= ~(1 << (target - 1));
    if (settings.interval) resumeIntervals[target - 1] = settings.interval;
    old = settings;
    if (workspace == target && !cycling()) switched = now;
    ++revisions[target - 1];
    reconcile();
}

void Views::visit(uint8_t target) {
    workspace = target;
    switched = now;
    const auto bit = 1 << (target - 1);
    if ((advanceOnReturn & bit) && prefs[target - 1].interval && viewCount() > 1)
        turnPage(1);
    advanceOnReturn &= ~bit;
}

void Views::reconcile() {
    const bool wasCycling = cycling();
    eligible = 0;
    for (int i = 0; i < 4; ++i) {
        Scan scan{cursors[i], indices[i]};
        counts[i] = enumerate(i + 1, nullptr, -1, &scan);
        if (signatures[i] != scan.signature) {
            signatures[i] = scan.signature;
            ++versions[i];
        }
        if (scan.exact >= 0) indices[i] = scan.exact;
        else if (scan.wanted.subject) indices[i] = scan.subject < 0 ? 0 : scan.subject;
        if (counts[i]) eligible |= 1 << i;
        if (indices[i] >= counts[i]) indices[i] = 0;
        if (counts[i] < 2) advanceOnReturn &= ~(1 << i);
    }
    if (cycling() != wasCycling) switched = now;
    if (!rotation) {
        const auto wanted = navigation.target;
        const uint8_t next = counts[wanted - 1] ? wanted : 1;
        if (next != workspace) visit(next);
    } else if (!(eligible & (1 << (workspace - 1)))) visit(step(1));
}

uint8_t Views::step(int direction) const {
    int next = workspace;
    do {
        next = (next + 3 + direction) % 4 + 1;
    } while (!(eligible & (1 << (next - 1)))); // Overview is always available.
    return next;
}

void Views::availability(uint8_t bit, bool present) {
    if (present) mask |= bit;
    else mask &= ~bit;
    if (bit == 2 || bit == 8) ++revisions[0];
    ++revisions[bit == 2 ? 1 : bit == 4 ? 2 : 3];
    reconcile();
}

// Don't mistake cached or model-specific detail
// cards for the first two providers' primary allowances.
const Views::Agent* Views::overview(int slot) const {
    const Agent* first = nullptr;
    for (int i = 0; i < count; ++i) {
        const auto& item = cards[active][i];
        if (item.rows[0].left < 0 || !strcmp(item.note, "Stale")) continue;
        if (!first) {
            if (!slot) return &item;
            first = &item;
        } else if (item.icon != first->icon || strcmp(item.name, first->name)) {
            return &item;
        }
    }
    return nullptr;
}

void Views::turnPage(int direction) {
    auto i = workspace - 1;
    indices[i] = (indices[i] + counts[i] + direction) % counts[i];
    cursors[i] = bookmark(workspace);
    ++revisions[i];
    switched = now;
}

void Views::clearDesktopData() {
    desktopLocked = false;
    system = {};
    weather = {};
    mask = 1;
    ++revisions[2];
    ++revisions[3];
    clearAgents();
}

void Views::clearAgents() {
    count = received = expected = 0;
    for (auto& bank : cards)
        for (auto& item : bank) item = Agent{};
    availability(2, false);
}

bool Views::receiveAgents(JsonObjectConst doc) {
    const bool two = doc.containsKey("b");
    if (doc.size() != (two ? 7u : 6u) || !doc["batch"].is<uint32_t>() ||
        !integer(doc["at"], 0, capacity - 1) || !integer(doc["of"], 1, capacity)) return false;
    const unsigned at = doc["at"], total = doc["of"];
    const uint32_t id = doc["batch"];
    if (at + 1 + two > total || (at && (id != batch || at != received ||
        total != expected || now - stagingTime >= batchLifetime))) return false;
    Agent first{}, second{};
    if (!agent(doc["a"], first) || (two && !agent(doc["b"], second))) return false;
    if (!at) {
        batch = id;
        expected = total;
        stagingTime = now;
    }
    auto& next = cards[1-active];
    next[at] = first;
    if (two) next[at+1] = second;
    received = at + 1 + two;
    if (received == total) {
        active = 1-active;
        count = total;
        received = expected = 0;
        agentTime = now;
        availability(2, true);
    }
    return true;
}

bool Views::navigate(JsonObjectConst doc) {
    if (doc.containsKey("page")) {
        // The timer can move between rendering and receiving this command.
        // Match the exact menu that was displayed, not the current position.
        const bool setMode = doc.containsKey("mode"), timed = doc.containsKey("seconds");
        if (doc.size() != size_t(5 + setMode + timed) || !integer(doc["target"],1,4) ||
            !integer(doc["page"],1,128) || !integer(doc["viewToken"],1,INT_MAX) ||
            !validPage(doc["target"], doc["page"], doc["viewToken"]) ||
            (setMode && !integer(doc["mode"],0,2)) ||
            (timed && (!setMode || !integer(doc["seconds"],5,60)))) return false;
        const uint8_t next = doc["target"];
        const uint8_t nextMode = setMode ? doc["mode"].as<uint8_t>() : mode();
        if (timed) {
            const uint8_t s = doc["seconds"];
            if (!nextMode || (s != 5 && s != 10 && s != 30 && s != (nextMode == 1 ? 15 : 60))) return false;
            if (nextMode == 2) navigation.workspaceSeconds = s;
            else {
                resumeIntervals[next - 1] = s;
                if (prefs[next - 1].interval) prefs[next - 1].interval = s;
            }
        }
        navigation.rotateViews = nextMode == 1;
        rotation = nextMode == 2 ? navigation.workspaceSeconds : 0;
        if (!rotation) advanceOnReturn = 0;
        workspace = next;
        indices[next - 1] = doc["page"].as<int>() - 1;
        remember();
        return true;
    }
    const bool legacy = doc.containsKey("agentStep");
    if (legacy || doc.containsKey("viewStep")) {
        auto delta = doc[legacy ? "agentStep" : "viewStep"];
        if (legacy ? (doc.size() != 3 || workspace != 2) :
                     (doc.size() != 4 || !integer(doc["target"], workspace, workspace))) return false;
        if (viewCount() <= 1 || !integer(delta, -1, 1) || !delta.as<int>()) return false;
        turnPage(delta.as<int>());
        remember();
        return true;
    }
    const bool select = doc.containsKey("workspace"), move = doc.containsKey("step");
    const bool rotate = doc.containsKey("rotation"), on = doc.containsKey("power");
    if (doc.size() <= 2 || doc.size() != size_t(2 + select + move + rotate + on) ||
        (select && move) || (on && !doc["power"].is<bool>()) ||
        (select && !integer(doc["workspace"], 1, 4)) ||
        (move && (!integer(doc["step"], -1, 1) || doc["step"] == 0))) return false;
    const uint8_t next = select ? doc["workspace"].as<uint8_t>() :
                         move ? step(doc["step"].as<int>()) : workspace;
    if (!(eligible & (1 << (next - 1)))) return false;
    uint8_t seconds = rotation;
    if (rotate) {
        if (!doc["rotation"].is<uint8_t>()) return false;
        seconds = doc["rotation"];
        if (seconds != 0 && seconds != 5 && seconds != 10 && seconds != 30 && seconds != 60)
            return false;
    }
    if (!seconds) advanceOnReturn = 0;
    if (rotate) {
        if (seconds) navigation.workspaceSeconds = seconds;
        // A prior client explicitly stopping workspace rotation expects
        // the workspace's previous local behavior.
        navigation.rotateViews = !seconds && prefs[next - 1].interval;
    }
    workspace = next;
    rotation = seconds;
    if (select || move || rotate) remember();
    if (on) power = doc["power"];
    switched = now;
    return true;
}

bool Views::apply(JsonObjectConst doc, int64_t localMs) {
    if (doc["kind"] != "request") return false;
    if (doc["op"] == "view") return navigate(doc);
    const bool clear = doc.size() == 3 && doc["clear"].is<bool>() && doc["clear"].as<bool>();
    if (doc["op"] == "agents") {
        if (!clear) return receiveAgents(doc);
        clearAgents();
    } else if (doc["op"] == "system") {
        if (!clear && (doc.size() != 7 || !integer(doc["cpu"], 0, 100) || !integer(doc["ram"], 0, 100) ||
                       !integer(doc["temp"], -1, 200) || !integer(doc["down"], -1, INT_MAX) ||
                       !integer(doc["up"], -1, INT_MAX))) return false;
        system = clear ? System{} : System{doc["cpu"], doc["ram"], doc["temp"], doc["down"], doc["up"]};
        systemTime = now;
        availability(4, !clear);
    } else if (doc["op"] == "weather") {
        Weather next{};
        if (!clear && !forecast(doc, next)) return false;
        // Older helpers omit the location weekday. Anchor at receipt, never at redraw.
        if (!clear && next.weekday < 0 && localMs >= 0)
            next.weekday = (localMs / 86400000 + 4) % 7; // Unix epoch was Thursday.
        weather = next;
        weatherTime = now;
        availability(8, !clear);
    } else {
        return false;
    }
    return true;
}

bool Views::Row::advance(int elapsed, int8_t& modelLeft) {
    if (reset < 0) return false;
    const int before = minutes();
    if (reset <= elapsed) {
        reset = -1;
        left = 100;
        if (modelLeft >= 0) modelLeft = 100;
    } else reset -= elapsed;
    return before != minutes();
}

void Views::tick(uint32_t time) {
    const uint32_t previous = now;
    const uint8_t priorWorkspace = workspace;
    now = time;
    if (received && now - stagingTime >= batchLifetime) {
        received = expected = 0;
        for (auto& item : cards[1-active]) item = Agent{};
    }
    if (mask & 2) {
        const uint32_t age = now - agentTime;
        if (age >= hostLifetime) {
            // A fresh batch can straddle the previous snapshot’s deadline.
            count = 0;
            for (auto& item : cards[active]) item = Agent{};
            availability(2, false);
        } else {
            const int elapsed = age / 1000 - (previous - agentTime) / 1000;
            if (elapsed) {
                for (int i = 0; i < count; ++i) {
                    auto& card = cards[active][i];
                    for (int j = 0; j < 2; ++j) {
                        auto& r = card.rows[j];
                        // Overview can show a primary row from any Agents page.
                        if (r.advance(elapsed, card.modelLeft[j])) {
                            ++revisions[1];
                            if (j == 0 && r.reset < 0) ++revisions[0];
                        }
                    }
                }
            }
        }
    }
    if ((mask & 4) && now - systemTime >= hostLifetime) {
        system = System{};
        availability(4, false);
    }
    if (hasWeather() && now - weatherTime >= weatherLifetime) {
        weather = Weather{};
        availability(8, false);
    }
    if (!screenOn() || pairCode) {
        switched = now;
        return;
    }
    // One deadline. During workspace rotation, keep the current page for
    // the whole visit and advance it only on a subsequent automatic return.
    if (priorWorkspace != workspace) return;
    const auto interval = prefs[workspace - 1].interval;
    if (cycling()) {
        if (now - switched < rotation * 1000u) return;
        if (interval && viewCount() > 1) advanceOnReturn |= 1 << (workspace - 1);
        visit(step(1));
    } else if (mode() == 1 && workspace == navigation.target && viewCount() > 1 &&
               now - switched >= resumeIntervals[workspace - 1] * 1000u) {
        turnPage(1);
    }
}
} // namespace tv
