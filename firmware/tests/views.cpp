#include "display.h"
#include "preview.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
using namespace tv;
constexpr auto agents = R"("agents","at":0,"of":2,"batch":1,"a":"codex|Codex|Plus|5h,68,8040,25|7d,81,311520","b":"claude|Claude|Pro|5h,42,2880|7d,57,135480,84")";
constexpr auto systemData = R"("system","cpu":24,"ram":58,"temp":52,"down":3789,"up":684)";
constexpr auto weather = R"("weather","place":"Berlin","unit":"C","now":4,"code":2,"forecast":"1,6,61,-2,3,3,0,4,0")";

bool apply(Views& v, const char* fields, int64_t localMs = -1) {
    StaticJsonDocument<768> doc;
    assert(!deserializeJson(doc, std::string(R"({"kind":"request","op":)") + fields + "}"));
    return v.apply(doc.as<JsonObjectConst>(), localMs);
}

struct Screen final : Panel {
    std::array<uint16_t, side * side> pixels{};
    std::vector<int> bands;
    int pos = 0, end = 0, clears = 0;
    void clear(uint16_t color) override {
        pixels.fill(color);
        ++clears;
    }
    void beginBand(int top, int height) override {
        assert(pos == end && top >= 0 && height > 0 && top + height <= side);
        bands.push_back(top);
        pos = side * top;
        end = side * (top + height);
    }
    void row(const uint16_t* p) override {
        assert(pos + side <= end);
        std::copy_n(p, side, pixels.begin() + pos);
        pos += side;
    }
    void endBand() override { assert(pos == end); }
    void save(const char* theme, const char* name) const {
        auto file = fopen((std::string(theme) + "-" + name + ".ppm").c_str(), "wb");
        assert(file);
        fprintf(file, "P6\n%d %d\n255\n", side, side);
        for (auto v : pixels) {
            fputc((v >> 11) * 255 / 31, file);
            fputc(((v >> 5) & 63) * 255 / 63, file);
            fputc((v & 31) * 255 / 31, file);
        }
        assert(!fclose(file));
    }
};

void navigation() {
    Views v;
    const uint32_t start = UINT32_MAX - 100;
    v.tick(start);
    assert(v.available() == 1 && v.workspace == 1 && v.rotation == 0 && v.power);
    assert(!apply(v, R"("view","workspace":3,"power":false)") && v.power);
    assert(apply(v, systemData) && apply(v, weather));
    assert(v.available() == 13 && v.hasWeather() && !strcmp(v.place(), "Berlin"));
    assert(apply(v, R"("view","step":-1,"rotation":5)") && v.workspace == 4);
    v.tick(start + 4999);
    assert(v.workspace == 4);
    v.tick(start + 5000);
    assert(v.workspace == 1);
    v.tick(start + 10000);
    assert(v.workspace == 3);
    assert(apply(v, R"("view","step":1)") && v.workspace == 4 && v.rotation == 5);
    assert(apply(v, R"("view","rotation":10,"power":false)") && !v.power);
    v.tick(start + 30000);
    assert(v.workspace == 4 && apply(v, R"("view","power":true)") && v.rotation == 10);
    v.pairCode = 42;
    v.tick(start + 40000);
    assert(v.workspace == 4);
    v.pairCode = 0;
    assert(apply(v, agents) && v.available() == 15);
    assert(apply(v, R"("view","workspace":3,"rotation":0)") && !v.rotation);
    v.tick(start + 89999);
    assert(v.workspace == 3);
    v.tick(start + 90000);
    assert(v.workspace == 1 && v.available() == 11);
    v.tick(start + 130000);
    assert(v.available() == 9);
    v.tick(start + 10800000);
    assert(v.available() == 1 && !v.hasWeather() && !*v.place());
    assert(apply(v, R"("agents","at":0,"of":1,"batch":2,"a":"grok|Grok||Daily,0,1|")") && v.available() == 3);
    v.tick(start + 10801000);
    assert(v.available() == 3 && v.overview(0)->rows[0].left == 100 && v.overview(0)->rows[0].reset == -1);
    assert(apply(v, R"("agents","at":0,"of":1,"batch":3,"a":"agy|Gemini||Weekly,50,-1|")") && v.available() == 3);
    assert(apply(v, R"("agents","clear":true)") && v.available() == 1);
    assert(apply(v, agents) && apply(v, weather));
    assert(apply(v, R"("view","workspace":2,"rotation":60)"));
    assert(apply(v, R"("agents","clear":true)") && v.workspace == 4 && v.rotation == 60);
}

void staticPages() {
    Views v;
    assert(apply(v,R"("view","workspace":1)"));
    assert(apply(v,weather) && apply(v,agents));
    assert(v.current().kind == 0 && v.viewIndex() == 4);
    assert(apply(v,R"("view","target":1,"viewStep":-1)"));
    assert(v.current().kind == 2 && v.viewCount() == 3);
    assert(apply(v,systemData));
    v.configure(3,{1,10,7});
    assert(apply(v,R"("view","workspace":3)"));
    assert(apply(v,R"("view","target":3,"viewStep":-1)") && v.viewIndex() == 4);
    const auto old = v.viewToken(3);
    assert(apply(v,R"("system","cpu":2,"ram":81,"temp":50,"down":-1,"up":500)"));
    assert(v.viewIndex() == 3 && v.current().row == 1 && old != v.viewToken(3));
    const auto token = v.viewToken(3);
    assert(apply(v,R"("system","cpu":12,"ram":12,"temp":51,"down":-1,"up":700)"));
    assert(v.viewToken(3) == token && v.viewIndex() == 3);
    v.configure(3,{0,10,7});
    assert(apply(v,systemData) && v.current().duo && v.current().kind == 2);
    v.configure(3,{1,10,7});
    assert(v.viewIndex() == 4);
    v.tick(90000);
    assert(v.workspace == 1 && v.current().kind == 2);
    assert(apply(v,systemData) && v.workspace == 3 && v.viewIndex() == 4);
    assert(apply(v,R"("view","workspace":4)") && apply(v,R"("view","target":4,"viewStep":1)"));
    v.tick(10900000);
    assert(v.workspace == 1 && apply(v,weather) && v.workspace == 4 && v.current().kind == 1);
}

void coordinated() {
    Views v;
    const uint32_t start = UINT32_MAX - 1000;
    auto tick = [&](unsigned delta) { v.tick(start + delta); };
    tick(0);
    assert(apply(v, weather));
    v.configure(4, {0, 5, 3});
    assert(apply(v, R"("view","workspace":4,"rotation":10)"));
    tick(5000);
    tick(9999);
    assert(v.workspace == 4 && v.viewIndex() == 1); // No second timer.
    tick(10000);
    assert(v.workspace == 1);
    tick(20000);
    assert(v.workspace == 4 && v.viewIndex() == 2);
    v.configure(4, {0, 15, 3});
    tick(30000);
    tick(40000);
    assert(v.workspace == 4 && v.viewIndex() == 1);
    tick(45000);
    assert(v.viewIndex() == 1); // No remainder from the last visit.
    assert(apply(v, R"("view","target":4,"viewStep":1)"));
    tick(50000);
    assert(v.workspace == 4 && v.viewIndex() == 2);
    tick(55000);
    assert(v.workspace == 1);
    v.configure(4, {0, 0, 3}); // Pin even while away.
    tick(65000);
    assert(v.workspace == 4 && v.viewIndex() == 2 && v.resumeIntervals[3] == 15);
    v.configure(4, {0, v.resumeIntervals[3], 3});
    assert(apply(v, R"("view","rotation":0)"));
    tick(79999);
    assert(v.viewIndex() == 2);
    tick(80000);
    assert(v.workspace == 4 && v.viewIndex() == 1);
    v.desktopLocked = true;
    tick(99000);
    assert(v.viewIndex() == 1 && !v.screenOn() && v.power);
    v.desktopLocked = false;
    tick(113999);
    assert(v.viewIndex() == 1);
    tick(114000);
    assert(v.viewIndex() == 2);
    assert(apply(v, agents) && apply(v, systemData));
    v.desktopLocked = true;
    v.clearDesktopData();
    assert(v.screenOn() && !v.hasWeather() && !v.agentPages() && v.workspace == 1 && v.available() == 1);
}

void layouts() {
    Views v;
    for (const auto& prefs : v.prefs) assert(prefs.layout == 0);
    assert(v.current().kind == 0 && !v.current().duo && v.viewCount() == 1);
    assert(apply(v, weather) && v.current().kind == 2 && v.current().duo);
    assert(apply(v, agents) && apply(v, systemData) && apply(v, weather));
    assert(v.current().kind == 1 && v.current().duo && v.current().agent == v.overview(0));
    v.configure(1, {0, 0, 7});
    assert(v.current().kind == 1 && v.current().duo && v.viewCount() == 3);
    assert(apply(v, R"("view","target":1,"viewStep":-1)") && v.current().kind == 2);
    assert(apply(v, R"("view","target":1,"viewStep":1)") && v.current().kind == 1);
    v.configure(1, {1, 0, 7});
    assert(v.viewCount() == 1 && !v.current().duo);
    v.configure(1, {2, 0, 7});
    assert(v.viewCount() == 4 && v.current().duo && v.current().agent);
    v.configure(1, {0, 0, 4});
    assert(v.current().kind == 2 && v.viewCount() == 1);
    assert(apply(v, R"("weather","clear":true)") && v.current().kind == 0);
    assert(apply(v, R"("view","workspace":2,"rotation":5)"));
    assert(v.viewCount() == 2 && v.current().duo);
    v.configure(2,{1,10,3});
    assert(v.viewCount() == 4 && !v.current().duo && v.current().row == 0);
    v.tick(5000);
    assert(v.workspace == 3 && v.viewCount() == 2 && v.current().duo);
    v.tick(10000);
    v.tick(15000);
    assert(v.workspace == 2 && v.viewIndex() == 2);
    v.tick(20000);
    v.tick(25000);
    v.tick(30000);
    assert(v.workspace == 2 && v.viewIndex() == 3 && v.current().row == 0);
    assert(!apply(v,R"("view","viewStep":1,"target":3)"));
    assert(apply(v,R"("view","viewStep":1,"target":2)") && v.rotation == 5 && v.viewIndex() == 4);
    // Changing only the page timer holds the current position across visits.
    auto pinned = v;
    pinned.configure(2,{1,0,3});
    assert(pinned.rotation == 5 && pinned.viewIndex() == 4 && pinned.resumeIntervals[1] == 10);
    for (uint32_t t = 35000; t <= 60000; t += 5000) pinned.tick(t);
    assert(pinned.workspace == 2 && pinned.viewIndex() == 4);
    assert(apply(pinned,R"("view","viewStep":1,"target":2)") && pinned.viewIndex() == 1);
    v.configure(2,{1,10,2}); // No text-only cards: skip this workspace.
    assert(v.workspace == 3 && v.available() == 5 && v.agentPages() == 1);
    v.configure(3,{0,0,2});
    assert(v.viewCount() == 1 && !v.current().duo && v.current().kind == 1);
    v.configure(3,{0,0,1});
    assert(v.viewCount() == 1 && !v.current().duo && v.current().kind == 0);
    v.configure(3,{2,0,7});
    assert(v.viewCount() == 2 && v.current().duo);
    v.configure(3,{1,0,7});
    assert(v.viewCount() == 4 && !v.current().duo);
    v.configure(3,{0,0,4});
    assert(v.viewCount() == 1 && v.current().duo);
    assert(apply(v, R"("system","cpu":1,"ram":2,"temp":-1,"down":-1,"up":0)"));
    assert(!v.current().duo && v.current().row == 1);
    assert(apply(v, R"("system","cpu":1,"ram":2,"temp":-1,"down":-1,"up":-1)"));
    assert(v.workspace == 1 && v.available() == 1);
    assert(apply(v,weather) && apply(v,R"("view","workspace":4,"rotation":0)"));
    assert(v.current().duo && v.viewCount() == 2);
    assert(apply(v,R"("weather","place":"A Long Place Name","unit":"C","now":4,"code":56,"forecast":"1,6,61,-2,3,3,0,4,0")"));
    assert(!v.current().duo && v.viewCount() == 2);
    assert(apply(v,R"("weather","place":"Berlin","unit":"C","now":-10,"code":56,"forecast":"-12,6,61,-2,3,3,0,4,0")"));
    assert(!v.current().duo && v.viewCount() == 2);
    v.configure(4,{2,5,3});
    assert(v.current().duo && v.viewCount() == 2);
    v.tick(34999);
    assert(v.current().kind == 0);
    v.tick(35000);
    assert(v.current().kind == 1 && !v.current().duo);
    assert(apply(v, R"("view","viewStep":-1,"target":4)"));
    v.tick(36000);
    assert(v.current().kind == 0 && !v.rotation);
}

void autoAgents() {
    auto card = [](const char* text, bool together, bool mixed = false) {
        Views v;
        const auto msg = std::string(R"("agents","at":0,"of":1,"batch":4,"a":")") + text + '"';
        assert(apply(v, msg.c_str()) && apply(v, R"("view","workspace":2)"));
        v.configure(2,{0,0,3});
        assert(v.current().duo == together && v.viewCount() == (together ? 1 : 2));
        if (!together) {
            assert(apply(v, R"("view","target":2,"viewStep":1)") && v.current().row == 1);
            v.configure(2,{2,0,3});
            assert(v.current().duo == !mixed && v.viewCount() == (mixed ? 2 : 1));
        }
    };
    card("codex|Codex|Plus|5h,99,60|7d,81,60", true);
    card("codex|Codex|Plus|5h,0,60|7d,0,60", true);
    card("codex|Codex|Plus|Allowance W,99,60|7d,81,60", false);
    card("codex|Long account #1|Business|5h,99,60|7d,81,60", false);
    card("codex|Codex||5h,99,60|Plan Plus", false, true);
    card("summary|All agents||Today 38 prompts|Today 6 sessions", true);
    card("summary|All agents||Week 14.5K tokens|Today 38 prompts", false);
    card("summary|All agents||Top Opus 4.8|Busiest 2024-12-25", true);
    card("summary|All agents||Top Very Long Model Name|Busiest 2024-12-25", false);
    card("summary|All agents||Today 1234567 tokens|Today 38 prompts", false);
    card("summary|All agents||Top Opus 4.8|Today 38 prompts", false);
    card("local|Inkling 2 Mini|Shared*|Context 128K tokens|Memory 12 GiB", true);
    card("local|Qwen3.8 27B|Local|Status Running|Benchmark 23 tok/s", true);
    card("local|Model #2|Paired|Status Running|Context 32K tokens", true);
    card("local|Inkling2 Small|Local|Status Stopped|Update Available", true);
    card("local|Local||Update available|Shared", false);
    card("openrouter|OpenRouter||Balance $5.50|Funded $20", true);
    card("openrouter|OpenRouter||Balance $5.50|Plan Plus", false);
}

void overlappingBatches() {
    constexpr auto first = R"("agents","batch":2,"at":0,"of":2,"a":"local|Local||Status Running|")";
    constexpr auto last = R"("agents","batch":2,"at":1,"of":2,"a":"local|Local||Status Active|")";
    Views v;
    assert(apply(v, agents));
    v.tick(89990);
    assert(apply(v, first));
    v.tick(90010);
    assert(!v.agentPages() && apply(v, last) && v.agentPages());
    assert(apply(v, first) && apply(v, R"("agents","clear":true)") && !apply(v,last));
    assert(apply(v, first));
    v.tick(110010);
    v.tick(UINT32_MAX);
    v.tick(90011);
    assert(!apply(v, last));
}

void agentFiltering() {
    for (uint8_t layout : {0, 1, 2}) {
        Views v;
        assert(apply(v, R"("agents","batch":1,"at":0,"of":2,"a":"codex|Codex|Plus|Weekly,50,-1|Balance $12.50","b":"codex|Codex|Plus|Funded $30.00|")"));
        assert(apply(v, R"("view","workspace":2)"));
        v.configure(2,{layout,0,1});
        assert(v.viewCount() == 1 && !v.current().duo && !v.current().kind && v.current().row == 0);
        v.configure(2,{layout,0,2});
        assert(v.viewCount() == 2 && v.current().kind == 1 && v.current().row == 1);
        assert(apply(v, R"("view","target":2,"viewStep":1)"));
        assert(!strcmp(v.current().agent->rows[v.current().row].label, "Funded $30.00"));
        assert(apply(v, R"("agents","batch":2,"at":0,"of":1,"a":"codex|Codex||Usage unavailable|Named M 30% used")"));
        assert(v.available() == 1);
        v.configure(2,{layout,0,1});
        assert(apply(v, R"("view","workspace":2)") && v.viewCount() == 1 && v.current().row == 1);
        assert(apply(v, R"("agents","batch":3,"at":0,"of":1,"a":"local|Local model|Cached|Custom model|")"));
        assert(v.available() == 1);
        v.configure(2,{layout,0,3});
        assert(v.available() == 1);
    }
    Views v;
    v.configure(2,{0,0,3});
    assert(apply(v, R"("agents","batch":1,"at":0,"of":2,"a":"codex|Codex #1*|Pro|Weekly,50,-1|","b":"local|Inkling 2 Mini|Local|Status Stopped|")"));
    assert(apply(v, R"("view","workspace":2)"));
    assert(apply(v, R"("agents","batch":2,"at":0,"of":3,"a":"local|Inkling 2 Mini|Local*|Status Running|","b":"codex|Codex #1|Pro|Session,55,-1|Weekly,20,-1")"));
    assert(v.viewIndex() == 1 && v.current().agent->rows[0].left == 50);
    assert(apply(v, R"("agents","batch":2,"at":2,"of":3,"a":"codex|Codex #1|Pro|Balance $12|Funded $20")"));
    assert(v.viewIndex() == 2 && v.current().duo && v.current().agent->rows[1].left == 20);
    assert(apply(v, R"("view","target":2,"viewStep":1)"));
    assert(apply(v, R"("view","workspace":1)"));
    assert(apply(v, R"("agents","batch":3,"at":0,"of":2,"a":"codex|Codex #1|Pro|Balance $11|Funded $20","b":"local|Inkling 2 Mini|Local|Status Failed|")"));
    assert(apply(v, R"("view","workspace":2)") && v.viewIndex() == 1);
    assert(apply(v, R"("view","target":2,"viewStep":1)"));
    assert(apply(v, R"("agents","batch":4,"at":0,"of":2,"a":"local|Inkling 2 Mini|Local|Status Running|","b":"codex|Codex #1|Pro|Balance $10|Funded $20")"));
    assert(v.viewIndex() == 1 && !strcmp(v.current().agent->rows[0].label,"Status Running"));
}

void render(bool light, bool preview) {
    State s;
    s.localMs = 1798195320000LL;
    s.hour12 = true;
    s.link = Link::Online;
    s.signal = 4;
    s.host = Host::Desktop;
    if (light) s.colors = {rgb565(0xeff1f5), rgb565(0x4c4f69), rgb565(0x4c4f69), rgb565(0x1e66f5), rgb565(0xd20f39)};
    auto& v = s.views;
    Screen panel;
    Display display;
    auto draw = [&](const char* name = nullptr) {
        panel.bands.clear();
        display.update(panel, s);
        Screen fresh;
        Display().update(fresh, s);
        assert(panel.pixels == fresh.pixels && panel.clears == 1);
        if (!v.pairCode && !s.setupKey[0] && !s.otaKey[0] && s.ota.phase == OtaPhase::Idle) {
            // The browser receives the same pixels, not a second approximation.
            static std::vector<uint16_t> decoded;
            decoded.clear();
            char buffer[767];
            Preview sink(buffer, sizeof(buffer), [](const uint8_t* bytes, size_t n) {
                assert(n % 3 == 0);
                for (size_t i = 0; i < n; i += 3) {
                    assert(bytes[i] && decoded.size() % side + bytes[i] <= side);
                    decoded.insert(decoded.end(), bytes[i], (bytes[i+1] << 8) | bytes[i+2]);
                }
                return true;
            });
            Display{}.update(sink, s);
            assert(sink.finish() && decoded.size() == panel.pixels.size());
            assert(std::equal(decoded.begin(), decoded.end(), panel.pixels.begin()));
        }
        // Catch text or icons spilling into the bezel, including long fields.
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < 8; ++x) {
                assert(panel.pixels[y * side + x] == s.colors.background);
                assert(panel.pixels[(y + 1) * side - 1 - x] == s.colors.background);
            }
        }
        if (preview && name) panel.save(light ? "light" : "dark", name);
    };
    const auto palette = s.colors;
    s.colors.foreground = s.colors.bright = s.colors.accent = s.colors.background;
    draw();
    assert(std::any_of(panel.pixels.begin(), panel.pixels.end(), [&](auto p) { return p != s.colors.background; }));
    s.colors = palette;
    draw("standalone");
    const auto standalone = panel.pixels;
    auto pixel = [&](int x, int y) { return panel.pixels[y * side + x]; };
    auto hasInk = [&](int x, int y, int width, int height) {
        for (int row = y; row < y + height; ++row)
            for (int col = x; col < x + width; ++col)
                if (panel.pixels[row * side + col] != s.colors.background) return true;
        return false;
    };
    strcpy(s.otaKey, "AAAAABBBBBCCCCCDDDDD");
    draw();
    assert(hasInk(20,136,200,24));
    s.ota = {OtaPhase::Preparing, 0};
    draw();
    assert(panel.bands.front() == 40 && !hasInk(20,136,200,7)); // No stale approval code.
    const auto preparing = panel.pixels;
    const auto rail = pixel(20,148);
    assert(rail != s.colors.accent && rail != s.colors.background);
    assert(pixel(219,148) == rail);
    s.otaKey[0] = 0;
    s.ota = {OtaPhase::Staging, 25};
    draw("ota-staging");
    assert((panel.bands == std::vector<int>{112,143}));
    assert(pixel(69,148) == s.colors.accent && pixel(70,148) == rail);
    assert(std::equal(preparing.begin()+174*side, preparing.end(), panel.pixels.begin()+174*side));
    for (auto phase : {OtaPhase::VerifyStaged, OtaPhase::Snapshot, OtaPhase::FinalVerify}) {
        const auto previous = panel.pixels;
        s.ota.phase = phase;
        draw();
        assert(panel.bands == std::vector<int>{112} && panel.pixels != previous);
    }
    draw();
    assert(panel.bands.empty());
    s.ota = {OtaPhase::Rebooting, 100};
    draw("ota-rebooting");
    assert((panel.bands == std::vector<int>{112,143}));
    assert(pixel(219,148) == s.colors.accent && pixel(220,148) == s.colors.background);
    assert(hasInk(20,174,200,24));
    s.ota = {};
    draw();
    assert(panel.pixels == standalone);
    assert(apply(v, weather));
    draw("overview-weather");
    const auto clockAndDate = panel.pixels;
    assert(hasInk(0,116,side,24) && !hasInk(0,140,side,36));
    assert(hasInk(52,180,72,24) && hasInk(160,176,60,32));
    assert(!hasInk(0,208,side,32));
    assert(apply(v, agents) && apply(v, systemData));
    assert(v.current().duo && v.current().agent);
    draw("summary");
    // All summaries share the clock and date; short titles use only the lower row.
    assert(std::equal(clockAndDate.begin() + 40*side, clockAndDate.begin() + 152*side,
                      panel.pixels.begin() + 40*side));
    assert(!hasInk(0,152,side,28) && hasInk(20,180,20,24));
    v.configure(1, {0,0,7});
    draw("overview");
    v.configure(1, {2,0,7});
    draw();
    // 68% left fills 32% of the track. The model tick is at 75% used.
    assert(pixel(83, 212) == s.colors.accent && pixel(84, 212) != s.colors.accent);
    assert(pixel(169, 212) == s.colors.bright);
    // Only the affected allowance warns, starting at exactly 90% used.
    assert(apply(v, R"("agents","at":0,"of":1,"batch":7,"a":"codex|Codex|Plus|5h,10,120,54|7d,11,120,1")"));
    draw("urgent-summary");
    assert(pixel(20,212) == s.colors.urgent && pixel(111,207) == s.colors.urgent);
    const auto normal = s.colors.urgent;
    s.colors.urgent = s.colors.foreground;
    draw();
    assert(pixel(20,212) == s.colors.foreground);
    s.colors.urgent = normal;
    assert(apply(v, R"("view","workspace":2)"));
    draw("urgent");
    assert(pixel(20,151) == normal && pixel(111,146) == normal);
    assert(pixel(20,216) == s.colors.accent && pixel(217,211) == s.colors.bright);
    for (int y = 0; y < side; ++y)
        if (y < 146 || y > 156)
            for (int x = 0; x < side; ++x) assert(pixel(x,y) != normal);
    v.configure(2,{1,0,3});
    draw("urgent-focus");
    assert(pixel(20,174) == normal && pixel(111,169) == normal);
    v.configure(2,{0,10,3});
    assert(apply(v, agents) && apply(v, R"("view","workspace":1)"));
    draw();
    for (auto invalid : {
        R"("view")", R"("view","step":0)", R"("view","workspace":5)", R"("view","power":0)",
        R"("view","step":1,"workspace":1)", R"("view","rotation":1,"power":false)",
        R"("view","workspace":2,"extra":1)", R"("view","workspace":"2")",
        R"("agents","clear":false)", R"("agents","at":0,"of":65,"batch":2,"a":"a|b||c|")",
        R"("agents","at":1,"of":2,"batch":3,"a":"a|b||c|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,101,12|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,2147483648|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,-2|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,0,10|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,12,|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,12,-1|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,12,101|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,12,2147483648|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,12,1.5|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Test,50,12,10,20|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||Plan|Test,50,12,15x")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||c|","b":"a|b||c|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|email@invalid||c|")",
        R"("agents","at":0,"of":1,"batch":2,"a":"a|b||c|d|e")",
        R"("agents","at":0,"of":1,"batch":2,"a":null)",
        R"("system","cpu":3.5,"ram":100,"temp":48,"down":0,"up":5)",
        R"("system","cpu":0,"ram":101,"temp":48,"down":0,"up":5)",
        R"("system","cpu":0,"ram":100,"temp":48,"down":0,"up":-2)",
        R"("weather","place":"Other","unit":"K","now":0,"code":1,"forecast":"0,0,1,1,2,2,0,0,0")",
        R"("weather","place":"Other","unit":"C","now":0,"code":1,"forecast":"0,0,1,2,1,2,0,0,0")",
        R"("weather","place":"Other","unit":"F","now":0,"code":1,"forecast":"0,0,1,2,3,2,0,0,100")",
        R"("weather","place":"Other","unit":"F","now":0,"code":1,"forecast":"0,0,1,2,3,2,0,0")",
        R"("weather","place":"abcdefghijklmnopqrstuvwxy","unit":"C","now":0,"code":1,"forecast":"0,0,1,2,3,2,0,0,1")",
        R"("weather","place":"\u0000","unit":"C","now":0,"code":1,"forecast":"0,0,1,2,3,2,0,0,1")"}) {
        assert(!apply(v, invalid));
    }
    draw();
    assert(panel.bands.empty() && v.workspace == 1 && !v.rotation && v.power && v.available() == 15);
    assert(!strcmp(v.place(), "Berlin"));
    s.localMs += 60000;
    draw();
    assert(panel.bands == std::vector<int>{56});
    s.localMs -= 60000;
    assert(apply(v, R"("view","workspace":2)") && v.workspace == 2);
    draw("agents");
    assert(pixel(83,151) == s.colors.accent && pixel(84,151) != s.colors.accent);
    assert(pixel(169,151) == s.colors.bright && pixel(169,216) != s.colors.bright);
    for (int y = 148; y <= 153; ++y)
        assert((pixel(20, y) == s.colors.accent) == (y >= 149 && y < 153));
    v.configure(2, {1,0,3});
    draw("focus");
    assert(pixel(83,174) == s.colors.accent && pixel(169,174) == s.colors.bright);
    v.configure(2, {0,10,3});
    // Refresh all accounts as one ordered snapshot, never a partial one.
    assert(apply(v, R"("agents","at":0,"of":3,"batch":20,"a":"cursor|Cursor #1*|Pro|Monthly,45,103000|Auto,32,103000","b":"openrouter|OpenRouter||Balance USD 21.80|Spend USD 8.20")"));
    assert(v.agentPages() == 1 && !strcmp(v.current().agent->name, "Codex"));
    assert(!apply(v, R"("agents","at":2,"of":3,"batch":21,"a":"a|b||c|")"));
    assert(apply(v, R"("agents","at":2,"of":3,"batch":20,"a":"future|Custom|Stale|Last check 1h ago|")"));
    draw("accounts");
    assert(v.agentPages() == 2 && v.agentPage() == 1);
    assert(apply(v, R"("view","agentStep":-1)") && !v.current().duo);
    draw("custom");
    v.tick(10000);
    assert(v.agentPage() == 2 && v.mode() == 0); // No implicit local rotation.
    draw();
    assert(apply(v, agents));
    draw();

    v.configure(2, {0,0,3});
    draw();
    v.tick(69999);
    draw();
    assert(panel.bands.empty());
    v.tick(70000);
    draw();
    assert(!panel.bands.empty());
    assert(apply(v, R"("view","step":1,"rotation":30)") && v.workspace == 3);
    draw("system");
    assert(apply(v, R"("system","cpu":0,"ram":100,"temp":-1,"down":-1,"up":2147483647)"));
    draw("partial");
    assert(panel.bands.front() == 40);
    v.configure(3,{2,0,7});
    draw("both");
    assert(pixel(20,194) == s.colors.accent); // RAM at 100% is not an allowance.
    assert(apply(v,R"("view","target":3,"viewStep":1)"));
    draw("upload");
    assert(apply(v, R"("view","workspace":4)") && v.workspace == 4);
    draw("weather");
    const auto automatic = panel.pixels;
    auto nightReport = [&](const char* flag) {
        return apply(v, (std::string(weather) + ",\"night\":" + flag).c_str(), s.localMs);
    };
    assert(!nightReport("1") && !nightReport("null") && !nightReport("\"true\""));
    assert(nightReport("true"));
    draw("weather-night");
    assert(panel.pixels != automatic);
    assert(nightReport("false"));
    draw();
    assert(panel.pixels == automatic);
    v.configure(4,{1,0,3});
    draw("weather-focus");
    assert(hasInk(0,64,side,24) && hasInk(0,108,side,48) && hasInk(0,184,side,24));
    assert(!hasInk(0,208,side,32));
    v.configure(4,{2,0,3});
    draw("today");
    assert(automatic == panel.pixels);
    assert(hasInk(0,164,side,24) && hasInk(0,196,side,24) && !hasInk(0,220,side,20));
    assert(apply(v,R"("view","target":4,"viewStep":1)"));
    const auto clock = s.localMs;
    s.localMs = 86400000 - 1000;
    assert(apply(v, weather, s.localMs));
    draw("forecast");
    for (int top : {104,148,192}) assert(hasInk(0,top,side,24) && !hasInk(0,top+24,side,20));
    const auto thursday = panel.pixels;
    assert(nightReport("true"));
    draw();
    assert(panel.pixels == thursday); // Daily icons are always daytime.
    s.localMs += 1000;
    draw();
    assert(panel.pixels == thursday);
    auto report = [&](const char* day) {
        return apply(v, (std::string(weather) + ",\"weekday\":" + day).c_str(), s.localMs);
    };
    assert(!report("7") && !report("-1") && !report("true") && !report("1.5"));
    assert(report("4")); // The location is still Thursday, unlike the TV.
    draw();
    assert(panel.pixels == thursday);
    assert(report("5"));
    draw();
    assert(panel.pixels != thursday);
    s.localMs = clock;
    assert(apply(v, weather, s.localMs));
    v.configure(4,{0,0,3});
    draw();
    strcpy(s.address, "192.0.2.42");
    v.pairCode = 42;
    draw("pair");
    const auto pair = panel.pixels;
    v.pairDesktop = true;
    draw("pair-desktop");
    assert(!std::equal(pair.begin() + 65 * side, pair.begin() + 83 * side, panel.pixels.begin() + 65 * side));
    auto blank = [&](uint16_t color) { return color == s.colors.background; };
    assert(!std::all_of(pair.begin() + 178 * side, pair.end(), blank));
    assert(std::all_of(panel.pixels.begin() + 178 * side, panel.pixels.end(), blank));
    v.pairDesktop = false;
    draw();
    assert(panel.pixels == pair);
    assert(apply(v, R"("view","power":false)") && !v.power);
    v.pairCode = 0;
    display.update(panel, s);
    assert(panel.pixels == pair);
    assert(apply(v, R"("view","power":true)") && v.power);
    draw();
    assert(panel.pixels != pair);
    assert(apply(v, R"("agents","clear":true)") && apply(v, R"("view","workspace":1)"));
    draw("outlook");
    const auto outlook = panel.pixels;
    // Overview skips stale and text cards; its first meter can be off the current page.
    assert(apply(v, R"("agents","at":0,"of":3,"batch":2,"a":"codex|Codex|Stale|5h,5,-1|","b":"local|Local||Ready|")"));
    assert(apply(v, R"("agents","at":2,"of":3,"batch":2,"a":"claude|Claude||Weekly,1,10,19|")"));
    assert(v.agentPage() == 1 && v.overview(0)->modelLeft[0] == 19);
    assert(v.current().kind == 2); // Weather stays selected as an allowance appears before it.
    assert(apply(v, R"("view","target":1,"viewStep":-1)"));
    draw("weekly");
    assert(std::equal(outlook.begin() + 40*side, outlook.begin() + 152*side,
                      panel.pixels.begin() + 40*side));
    assert(hasInk(20,152,20,24) && hasInk(20,180,32,24));
    assert(pixel(20,212) == s.colors.urgent);
    assert(panel.pixels != outlook);
    v.tick(80000);
    assert(v.overview(0)->rows[0].left == 100 && v.overview(0)->modelLeft[0] == 100);
    draw("weekly-reset");
    assert(panel.bands.front() == 40);
    assert(pixel(20,212) == s.colors.bright);
    assert(apply(v, R"("agents","clear":true)"));
    draw();
    assert(panel.pixels == outlook);
    assert(apply(v, R"("system","clear":true)") && apply(v, R"("weather","clear":true)"));
    draw();
    assert(standalone == panel.pixels && panel.clears == 1);
    strcpy(s.setupName, "OmaVibeTV-0000");
    strcpy(s.setupKey, "EXAMPLE-ONLY");
    draw("setup");
    v.pairCode = 123456;
    draw("setup-code");
    v.pairCode = 0;
    draw();
    s.setupKey[0] = 0;
    strcpy(s.address, "192.168.100.100");
    v.pairCode = 123456;
    draw("long-url");
    v.pairCode = 0;
    for (auto font : {Font::JetBrains, Font::Adwaita, Font::Liberation}) {
        s.font = font;
        assert(apply(v, R"("weather","place":"abcdefghijklmnopqrstuvwx","unit":"F","now":-123,"code":56,"forecast":"-150,-100,95,-130,-120,71,-20,150,45")"));
        draw("long-outlook");
        assert(!hasInk(0,140,side,36) && !hasInk(0,176,52,32) && !hasInk(0,208,side,32));
        assert(hasInk(52,176,24,32) && hasInk(86,176,120,32));
        assert(apply(v, R"("view","workspace":4)"));
        v.configure(4,{0,0,3});
        if (v.current().kind) assert(apply(v,R"("view","target":4,"viewStep":1)"));
        assert(!v.current().duo);
        draw("long-weather");
        assert(hasInk(0,76,side,24) && hasInk(0,108,side,48) && !hasInk(0,208,side,32));
        v.configure(4,{2,0,3});
        draw("long-today");
        assert(hasInk(0,196,side,24) && !hasInk(0,220,side,20));
        assert(apply(v,R"("view","target":4,"viewStep":1)"));
        draw("long-forecast");
        for (int top : {112,152,192}) assert(hasInk(0,top,side,24) && !hasInk(0,top+24,side,16));
        assert(apply(v, R"("agents","at":0,"of":1,"batch":3,"a":"claude|Claude|Max|Session,0,61,0|Weekly,100,604800,100")"));
        assert(apply(v, R"("view","workspace":2)"));
        draw("limit");
        assert(pixel(219,151) == s.colors.urgent && pixel(220,151) == s.colors.background);
        assert(pixel(20,216) == s.colors.bright && pixel(19,216) == s.colors.background);
        assert(apply(v, R"("agents","at":0,"of":2,"batch":4,"a":"codex|Long account #1|Business|Allowance W,0,86340,5|Monthly,99,8636400,88","b":"claude|Long account #2|Stale|abcdefghijklmnopqrstuvwxyz|Weekly,0,1800,0")"));
        assert(!v.current().duo);
        draw("long-agents");
        v.configure(2,{2,0,3});
        assert(apply(v,R"("view","target":2,"viewStep":1)"));
        draw("stale");
        v.configure(2, {0,0,3});
        assert(apply(v, R"("agents","at":0,"of":1,"batch":4,"a":"summary|All agents||Top Very Long Model Name|Busiest 2024-12-25")"));
        draw("long-model");
        assert(apply(v, R"("agents","at":0,"of":1,"batch":5,"a":"summary|All agents||Week 14.5K tokens|Today 1.5M tokens")"));
        draw("tokens");
        // Both metric rows use the right column; no meters on detail cards.
        assert(std::find(panel.pixels.begin(), panel.pixels.begin()+90*side, s.colors.accent) != panel.pixels.begin()+90*side);
        assert(std::find(panel.pixels.begin()+90*side, panel.pixels.end(), s.colors.accent) == panel.pixels.end());
        for (int y : {115,177}) {
            int ink = 0;
            for (int i = y; i < y + 32; ++i)
                for (int x = 120; x < 220; ++x) ink += pixel(x,i) != s.colors.background;
            assert(ink > 200);
        }
        assert(apply(v, R"("agents","at":0,"of":1,"batch":6,"a":"summary|All agents||Top Opus 4.8|Busiest 2024-12-25")"));
        draw("details");
        const auto dayFirst = panel.pixels;
        s.date.order = 2;
        draw();
        assert(panel.pixels != dayFirst);
        s.date.order = 0;
        assert(apply(v, R"("agents","at":0,"of":1,"batch":7,"a":"openrouter|OpenRouter||Balance $35.50|")"));
        draw("balance");
        assert(apply(v, R"("agents","at":0,"of":2,"batch":40,"a":"local|Inkling 2 Mini|Shared*|Status Running|Benchmark 23 tok/s","b":"local|Inkling 2 Mini|Shared*|Context 128K tokens|Memory 12 GiB")"));
        draw("model-running");
        const auto model = panel.pixels;
        assert(apply(v, R"("view","target":2,"viewStep":1)"));
        draw("model-size");
        assert(std::equal(model.begin(), model.begin() + 112*side, panel.pixels.begin()) && model != panel.pixels);
        assert(apply(v, R"("agents","at":0,"of":1,"batch":41,"a":"local|Qwen3.8 27B|Local|Status Stopped|Update Available")"));
        draw("model-update");
        assert(apply(v, R"("agents","at":0,"of":1,"batch":42,"a":"local|Model #2|Paired*|Status Running|")"));
        draw("model-private");
        assert(apply(v, R"("agents","at":0,"of":1,"batch":43,"a":"local|Nemotron Bolt|Local|Status Installing 100%|")"));
        draw("model-setup");
        assert(apply(v, R"("agents","at":0,"of":1,"batch":44,"a":"codex|Codex|Plus|Balance $12.50|Funded $30.00")"));
        draw("funds");
        assert(apply(v, R"("agents","at":0,"of":1,"batch":8,"a":"codex|Long account #1|Business|Allowance W,0,86340,5|Monthly,99,8636400,88")"));
        assert(apply(v, R"("view","workspace":1)"));
        draw("long-summary");
        assert(!hasInk(0,140,side,12) && hasInk(20,180,32,24));
        assert(pixel(219,212) == s.colors.urgent);
        assert(apply(v, R"("agents","clear":true)"));
        draw();
    }
}
} // namespace

int main(int argc, char** argv) {
    static_assert(sizeof(Display) <= 512);
    static_assert(sizeof(Views::Agent) <= 92);
    navigation();
    staticPages();
    coordinated();
    layouts();
    autoAgents();
    overlappingBatches();
    agentFiltering();
    for (bool light : {false, true}) render(light, argc == 2 && !strcmp(argv[1], "--preview"));
    puts("PASS: workspace validation, rollover, expiry, navigation, usage meters, pairing, OTA progress and partial rendering");
}
