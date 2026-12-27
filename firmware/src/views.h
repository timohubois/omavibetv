#pragma once

#include <ArduinoJson.h>
#include <array>
#include <stdint.h>

namespace tv {
uint8_t agentIcon(const char* id);

struct WorkspacePrefs {
    uint8_t layout, interval, visible; // Auto / Focus / Duo, seconds, visible categories
    bool valid(uint8_t target) const;
};

using WorkspaceSettings = std::array<WorkspacePrefs, 4>;
constexpr WorkspaceSettings defaultWorkspaces = {{{0,0,7},{0,10,3},{0,10,7},{0,15,3}}};

using Intervals = std::array<uint8_t, 4>;
constexpr Intervals defaultResume = {10,10,10,15};

// Navigation stores semantic bookmarks, never readings, card text or account IDs.
struct Bookmark {
    uint32_t subject = 0, reading = 0;
};
struct Navigation {
    std::array<Bookmark, 4> selected{};
    uint8_t target = 1, workspaceSeconds = 30, rotateViews = 0, reserved = 0;
};

// Only preferences are persisted. Times are millis() samples, not wall-clock time.
class Views {
  public:
    uint8_t workspace = 1;
    uint8_t rotation = 0;
    Navigation navigation;
    uint8_t mode() const { return rotation ? 2 : navigation.rotateViews; }
    void restoreNavigation(const Navigation& prefs);
    void seedTokens(uint32_t seed) { tokenSeed = seed; }
    uint32_t viewToken(uint8_t target) const;
    bool validPage(uint8_t target, uint8_t page, uint32_t token) const;
    using Title = char[49];
    bool title(uint8_t target, uint8_t page, Title& out) const;
    void titles(uint8_t target, uint8_t start, char (&out)[1024]) const;
    Bookmark bookmark(uint8_t target) const;
    bool power = true; // Manual choice, independent of temporary lock blanking.
    bool lockFollow = true, desktopLocked = false;
    bool locked() const { return lockFollow && desktopLocked; }
    void clearDesktopData();
    bool screenOn() const { return !locked() && (power || pairCode); }
    Intervals resumeIntervals = defaultResume;
    bool pairDesktop = false;
    uint32_t pairCode = 0;
    WorkspaceSettings prefs = defaultWorkspaces;
    void tick(uint32_t now);
    bool apply(JsonObjectConst doc, int64_t localMs = -1);
    void configure(uint8_t target, WorkspacePrefs settings);
    void reconcile();
    uint8_t available() const { return eligible; }
    bool hasWeather() const { return mask & 8; }
    const char* place() const { return weather.place; }

    struct Row {
        int reset = -1;
        char label[27]{};
        int8_t left = -1;
        int minutes() const { return reset < 0 ? -1 : reset / 60 + (reset % 60 != 0); }
        bool advance(int elapsed, int8_t& modelLeft);
        void title(char (&out)[27]) const;
    };
    struct Agent {
        Row rows[2];
        char name[16]{}, note[9]{};
        uint8_t icon = 0;
        int8_t modelLeft[2] = {-1, -1};
        bool fitsPair() const;
        const char* modelOrigin() const;
    };
    struct Page {
        uint8_t kind = 0, row = 0;
        const Agent* agent = nullptr;
        bool duo = false;
    };
    Page current() const;
    uint8_t viewCount() const { return counts[workspace - 1]; }
    uint8_t viewIndex() const { return indices[workspace - 1] + 1; }
    uint32_t revision() const { return revisions[workspace - 1]; }
    // Legacy transport acknowledges the entire bank, even when some cards are hidden.
    uint8_t agentPages() const { return (count + 1) / 2; }
    uint8_t agentPage() const;
    const Agent* overview(int slot) const;
    struct System {
        int cpu, ram, temp, down, up;
    };
    struct Weather {
        char place[25], unit;
        int8_t weekday = -1; // Sunday = 0, unknown for legacy reports without a clock.
        bool night = false;
        int now, code;
        struct Day { int low, high, code; } forecast[3];
        bool fitsHighLow() const;
    };

  private:
    friend class Display;
    // Stage a complete refresh before replacing the visible set. A dropped
    // frame cannot mix accounts or extend the old snapshot's lifetime.
    static constexpr int capacity = 64;
    Agent cards[2][capacity];
    uint32_t batch = 0, stagingTime = 0;
    uint8_t active = 0, count = 0, expected = 0, received = 0;
    bool receiveAgents(JsonObjectConst doc);
    uint8_t pagesFor(const Agent& agent, Page (&pages)[2]) const;
    void remember();
    struct Scan;
    uint32_t tokenSeed = 0;
    uint32_t signatures[4]{}, versions[4]{};
    // Timed visits move these cursors, not the saved manual selections.
    Bookmark cursors[4]{};
    void turnPage(int direction);
    void clearAgents();
    uint8_t enumerate(uint8_t target, Page* selected, int index = -1, Scan* scan = nullptr) const;
    uint8_t indices[4]{}, counts[4] = {1,0,0,0};
    uint32_t revisions[4]{};
    uint8_t advanceOnReturn = 0;
    bool cycling() const { return rotation && eligible != 1; }
    void visit(uint8_t target);
    System system{};
    Weather weather{};
    uint8_t mask = 1, eligible = 1;
    uint32_t now = 0, switched = 0;
    uint32_t agentTime = 0, systemTime = 0, weatherTime = 0;
    uint8_t step(int direction) const;
    bool navigate(JsonObjectConst doc);
    void availability(uint8_t bit, bool present);
};
} // namespace tv
