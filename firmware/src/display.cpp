#include "display.h"

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef ARDUINO
#include <pgmspace.h>
#else
#define PROGMEM
static uint8_t pgm_read_byte(const uint8_t* p) {
    return *p;
}
#endif
#include "assets.h"

namespace tv {
namespace {
constexpr int digitWidth = 38, digitHeight = 52, textHeight = 24;
// Logical pixels. The atlas normalizes the visible heights, not the font em.
// Text advances: 12/16 px caps. Number advances: 24/40 px caps.
constexpr int small = 10, body = 12, metric = 20, hero = 32;
constexpr int iconSize = 24, barTop = 16, bodyTop = barTop + iconSize;
constexpr int margin = 20, edge = side - margin, contentWidth = edge - margin;
constexpr int heading = 64, mark = margin + 10, afterIcon = margin + 32;
constexpr int faces = int(Font::Count);
constexpr int samples = density * density;
enum Icon { Logo, Square, Laptop, UsbIcon, Offline, Wifi, Down = 10, Up,
            Clear, PartlyCloudy, Cloudy, Fog, Rain, Snow, Storm, ClearNight, PartlyCloudyNight, FogNight,
            AgentFallback, AgentStart };
constexpr size_t agentCount = sizeof(assets::agentIds) / sizeof(assets::agentIds[0]);
constexpr char numbers[] = "0123456789-.%\xb0" "CFKMBT";
constexpr int numberCount = sizeof(numbers) - 1;
static_assert(sizeof(assets::digits) == faces * 12 * digitWidth * digitHeight * samples / 2);
static_assert(sizeof(assets::large) == faces * numberCount * (hero + 2) * 48 * samples / 2);
static_assert(sizeof(assets::medium) == faces * numberCount * (metric + 2) * 32 * samples / 2);
static_assert(sizeof(assets::text) == faces * 97 * (body + 2) * textHeight * samples / 2);
static_assert(sizeof(assets::compact) == faces * 97 * (small + 2) * textHeight * samples / 2);
static_assert(sizeof(assets::icons) == (AgentStart + agentCount) * iconSize * iconSize * samples / 2);
static_assert(sizeof(assets::weather) == (AgentFallback - Clear) * 50 * 50 * samples / 2);

int fit(int chars, int width = contentWidth) {
    return chars * body <= width ? body : small;
}

uint16_t blend(uint16_t bg, uint16_t fg, unsigned alpha) {
    if (alpha == 15)
        return fg;
    auto mix = [&](unsigned shift, unsigned mask) {
        return ((((bg >> shift) & mask) * (15 - alpha) + ((fg >> shift) & mask) * alpha + 7) / 15)
               << shift;
    };
    return mix(11, 31) | mix(5, 63) | mix(0, 31);
}

struct Condition { int icon; const char* label; };
Condition condition(int code, bool night = false) {
    switch (code) {
    case 0: return {night ? ClearNight : Clear, "Clear"};
    case 1: return {night ? PartlyCloudyNight : PartlyCloudy, "Mainly clear"};
    case 2: return {night ? PartlyCloudyNight : PartlyCloudy, "Partly cloudy"};
    case 3: return {Cloudy, "Overcast"};
    case 45: case 48: return {night ? FogNight : Fog, "Fog"};
    case 51: case 53: case 55: return {Rain, "Drizzle"};
    case 56: case 57: return {Rain, "Freezing drizzle"};
    case 61: case 63: case 65: return {Rain, "Rain"};
    case 66: case 67: return {Rain, "Freezing rain"};
    case 71: case 73: case 75: case 77: return {Snow, "Snow"};
    case 80: case 81: case 82: return {Rain, "Showers"};
    case 85: case 86: return {Snow, "Snow showers"};
    case 95: case 96: case 99: return {Storm, "Thunderstorm"};
    default: return {Cloudy, "Unknown"};
    }
}

// The wire reports remaining quota. Omarchy's meters show consumption.
int used(int left) { return left < 0 ? -1 : 100 - left; }

void resetLabel(char (&label)[16], int minutes) {
    const int hours = minutes / 60;
    if (minutes < 0) strcpy(label, "--");
    else if (hours >= 2400) strcpy(label, "99d+");
    else if (hours >= 24) snprintf(label, sizeof(label), "%dd %dh", hours / 24, hours % 24);
    else if (hours) snprintf(label, sizeof(label), "%dh %02dm", hours, minutes % 60);
    else snprintf(label, sizeof(label), "%dm", minutes);
}

const char* rateLabel(char (&label)[16], int rate) {
    if (rate < 1024) {
        snprintf(label, sizeof(label), "%d", rate);
        return "KiB/s";
    }
    const int unit = rate >= 1024 * 1024 ? 1024 * 1024 : 1024;
    snprintf(label, sizeof(label), "%d.%d", rate / unit, (rate % unit) * 10 / unit);
    return unit == 1024 ? "MiB/s" : "GiB/s";
}

const char* windowTitle(const char* label) {
    return !strcmp(label, "5h") ? "5h limit" : !strcmp(label, "7d") ? "7d limit" : label;
}

// Classify the same bounded phrases for layout and drawing. Unknown details
// stay readable on their own; adjacency alone isn't evidence of a pair.
struct Detail {
    enum Group { Single, Tokens, Activity, Highlights, Credit, Spending, Hardware } group = Single;
    char text[sizeof(Views::Row::label)];
    const char *name = nullptr, *context = "", *value = "";

    explicit Detail(const Views::Row& row) {
        strcpy(text, row.label);
        if (!strncmp(text, "Week ", 5) || !strncmp(text, "Today ", 6)) {
            char* amount = strchr(text, ' ') + 1;
            value = amount;
            char* unit = strchr(amount, ' ');
            if (unit) {
                if (!strcmp(unit, " tokens") || !strcmp(unit, " token")) name = "Tokens";
                if (!strcmp(unit, " prompts") || !strcmp(unit, " prompt")) name = "Prompts";
                if (!strcmp(unit, " sessions") || !strcmp(unit, " session")) name = "Sessions";
                if (name) {
                    group = !strcmp(name, "Tokens") ? Tokens : Activity;
                    context = text[0] == 'W' ? "7 days" : "today";
                    *unit = 0;
                }
            }
        } else {
            struct Field { const char* key; Group group; };
            static constexpr Field fields[] = {
                {"Top", Highlights}, {"Busiest", Highlights}, {"Balance", Credit}, {"Funded", Credit},
                {"Cap", Spending}, {"Month spent", Spending}, {"30d spent", Spending},
                {"Last day", Spending}, {"UTC day", Spending}, {"Free resets", Single},
                {"Plan", Single}, {"Context", Hardware}, {"Memory", Hardware},
                {"Benchmark", Hardware}, {"Status", Hardware}, {"Update", Hardware}
            };
            for (const auto& field : fields) {
                const auto n = strlen(field.key);
                if (strncmp(text, field.key, n) || text[n] != ' ') continue;
                name = !strcmp(field.key, "Top") ? "Top model" :
                       !strcmp(field.key, "Busiest") ? "Busiest day" : field.key;
                value = text + n + 1;
                group = field.group;
                if (group == Hardware) {
                    auto* unit = strchr(text + n + 1, ' ');
                    if (unit && (!strcmp(unit, " tokens") || !strcmp(unit, " GiB") || !strcmp(unit, " tok/s"))) {
                        *unit = 0;
                        context = unit + 1;
                    }
                }
                break;
            }
        }
    }

    bool numeric() const {
        const char* digits = value + (*value == '$');
        return digits[0] >= '0' && digits[0] <= '9' && !digits[strspn(digits, "0123456789.KMBT")];
    }

    bool fits() const {
        if (group == Single || !*value) return false;
        if (numeric()) return strlen(name) * body + 12 + strlen(value) * metric <= contentWidth;
        return strlen(value) * body <= contentWidth;
    }
};

// Draw in ascending band order. On layout changes erase the spaces between
// bands in the same pass, so a page switch needn't clear and flash the panel.
struct Frame {
    Panel& panel;
    uint16_t* line;
    const Palette& palette;
    Font font;
    int cursor = -1;
#ifdef OMAVIBETV_HIDPI
    int subrow = 0;
#else
    static constexpr int subrow = 0;
#endif

    template <class Draw> void band(int top, int height, Draw draw) {
        const int start = cursor >= 0 ? cursor : top;
        if (top + height == start) return;
        panel.beginBand(start * density, (top + height - start) * density);
        for (int row = start * density; row < (top + height) * density; ++row) {
            const int y = row / density;
#ifdef OMAVIBETV_HIDPI
            subrow = row % density;
#endif
            std::fill_n(line, rasterSide, palette.background);
            if (y >= top) draw(y - top);
            panel.row(line);
        }
        panel.endBand();
        if (cursor >= 0) cursor = top + height;
    }

    void glyph(const uint8_t* bitmap, int width, int y, int x, uint16_t color) {
        x *= density;
        width *= density;
        const uint8_t* src = bitmap + width * (y * density + subrow) / 2;
        for (int i = 0; i < width; i += 2) {
            const uint8_t pair = pgm_read_byte(src++);
            if (!pair) continue;
            for (int j = 0; j < 2; ++j) {
                const int pos = x + i + j;
                const unsigned alpha = j ? pair & 15 : pair >> 4;
                if (alpha && pos >= 0 && pos < rasterSide)
                    line[pos] = blend(line[pos], color, alpha);
            }
        }
    }

    void left(const char* label, int x, int y, uint16_t color, int advance = 12) {
        const auto* masks = advance == body ? assets::text : assets::compact;
        const int width = advance + 2;
        for (; *label; ++label, x += advance) {
            const unsigned c = static_cast<unsigned char>(*label);
            const int index = c == 0xb0 ? 95 : c == 0xb7 ? 96 : int(c) - 32;
            if (index >= 0 && index < 97)
                glyph(masks + (int(font) * 97 + index) * width * textHeight * samples / 2,
                      width, y, x - 1, color);
        }
    }

    void right(const char* label, int x, int y, uint16_t color, int advance = 12) {
        left(label, x - int(strlen(label)) * advance, y, color, advance);
    }

    void icon(int slot, int center, int y, uint16_t color) {
        if (slot >= 0)
            glyph(assets::icons + iconSize * iconSize * samples / 2 * slot, iconSize, y, center - iconSize / 2, color);
    }

    void caption(int top, const char* label, uint16_t color, int preferred = 12) {
        const int length = strlen(label), advance = preferred == small ? small : fit(length);
        band(top, textHeight, [&](int y) {
            left(label, (side - length * advance) / 2, y, color, advance);
        });
    }

    // Split at a nearby space, or between characters for an unbroken name.
    void lines(int top, const char* label, uint16_t color, bool centered = false) {
        const int length = strlen(label);
        const int limit = contentWidth / body;
        int cut = length / 2;
        for (int i = std::max(1, length - limit); i <= limit && i < length; ++i)
            if (label[i] == ' ' && (label[cut] != ' ' || abs(i * 2 - length) < abs(cut * 2 - length)))
                cut = i;
        char first[limit + 1]{};
        memcpy(first, label, cut);
        for (const char* part : {static_cast<const char*>(first), label + cut + (label[cut] == ' ')}) {
            if (centered) caption(top, part, color);
            else band(top, textHeight, [&](int y) { left(part, margin, y, color); });
            top += textHeight;
        }
    }

    void bar(const State& state) {
        const auto& v = state.views;
        const auto fg = palette.foreground, dim = blend(palette.background, fg, 7);
        band(barTop, iconSize, [&](int y) {
            icon(Logo, margin + 8, y, palette.bright);
            for (int n = 0; n < 4; ++n) {
                const int center = 56 + n * 24;
                if (v.workspace == n + 1) icon(Square, center, y, palette.bright);
                else {
                    const char label[] = {char('1' + n), 0};
                    left(label, center - 5, y, v.available() & (1 << n) ? muted() : dim, 10);
                }
            }
            if (state.host != Host::None) icon(state.host == Host::Usb ? UsbIcon : Laptop, 188, y, muted());
            icon(state.link == Link::Online ? Wifi + std::min<int>(4, state.signal) : Offline, edge - 8, y, muted());
        });
    }

    void digits(int top, const char* label, const char* suffix = nullptr) {
        const int advance = 33;
        const int width = digitWidth + (int(strlen(label)) - 1) * advance;
        const int start = (side - width - (suffix ? 28 : 0)) / 2;
        band(top, digitHeight, [&](int y) {
            for (int i = 0; label[i]; ++i) {
                const int index = label[i] == ':' ? 10 : label[i] == '-' ? 11 : label[i] - '0';
                glyph(assets::digits + (int(font) * 12 + index) * digitWidth * digitHeight * samples / 2,
                      digitWidth, y, start + i * advance, index == 10 ? palette.accent : palette.bright);
            }
            if (suffix && y >= 28) left(suffix, start + width + 4, y - 28, palette.foreground, 10);
        });
    }

    void clock(int top, int64_t minute, bool hour12) {
        if (minute < 0) return digits(top, "--:--");
        int hour = (minute / 60) % 24;
        char label[8];
        snprintf(label, sizeof(label), hour12 ? "%d:%02d" : "%02d:%02d",
                 hour12 ? (hour + 11) % 12 + 1 : hour, int(minute % 60));
        digits(top, label, hour12 ? (hour < 12 ? "AM" : "PM") : nullptr);
    }

    void date(int top, int64_t minute, Link link, const DateStyle& style) {
        if (minute < 0)
            return caption(top, link == Link::Offline ? "Set time via USB" : "Waiting for time",
                           palette.foreground);
        const time_t local = minute * 60;
        tm date{};
        gmtime_r(&local, &date);
        char label[32];
        formatDate(label, date, style);
        caption(top, label, palette.foreground);
    }

    void number(const char* label, int x, int y, bool large) {
        const int width = (large ? hero : metric) + 2, height = large ? 48 : 32;
        const auto* masks = large ? assets::large : assets::medium;
        for (; *label; ++label, x += width - 2) {
            const int index = strchr(numbers, *label) - numbers;
            glyph(masks + (int(font) * numberCount + index) * width * height * samples / 2,
                  width, y, x - 1, palette.bright);
        }
    }

    enum class Meter { System, Allowance };

    void track(int center, int value, Meter kind, int marker = -1) {
        const bool alarm = kind == Meter::Allowance && value >= 90;
        constexpr int width = edge - margin;
        const int fill = (width * value + 50) / 100;
        const int tick = std::clamp((width * marker + 50) / 100 - 1, 0, width - 2);
        const auto rail = blend(palette.background, palette.accent, 3);
        band(center - 5, 11, [&](int y) {
            if (y >= 3 && y <= 6) {
                std::fill_n(line + margin * density, fill * density, alarm ? palette.urgent : palette.accent);
                std::fill_n(line + (margin + fill) * density, (width - fill) * density, rail);
            }
            if (marker >= 0) std::fill_n(line + (margin + tick) * density, 2 * density, alarm ? palette.urgent : palette.bright);
        });
    }

    void focus(int center, int percent, Meter kind, int marker = -1) {
        char label[8];
        snprintf(label, sizeof(label), "%d%%", percent);
        const int x = (side - int(strlen(label)) * hero) / 2;
        band(center - 24, 48, [&](int y) { number(label, x, y, true); });
        track(center + 42, percent, kind, marker);
    }

    void summary(const Views::Agent& a) {
        const auto& r = a.rows[0];
        char label[32], value[8];
        snprintf(label, sizeof(label), "%s \xb7 %.11s", a.name, r.label);
        snprintf(value, sizeof(value), "%d%%", used(r.left));
        // A changing percentage must not push the title between rows.
        const bool stacked = afterIcon + strlen(label) * small + 8 + 4 * body > edge;
        if (stacked) {
            band(152, textHeight, [&](int y) {
                icon(a.icon, mark, y, palette.accent);
                left(a.name, afterIcon, y, palette.foreground, small);
            });
        }
        band(180, textHeight, [&](int y) {
            if (!stacked) icon(a.icon, mark, y, palette.accent);
            left(stacked ? r.label : label, stacked ? margin : afterIcon, y, palette.foreground, small);
            right(value, edge, y, palette.bright);
        });
        track(212, used(r.left), Meter::Allowance, used(a.modelLeft[0]));
    }

    bool agentTitle(const Views::Agent& a, bool paired) {
        if (const char* origin = a.modelOrigin()) {
            // Reserve a second line for provenance so a model's name stays
            // at Body size and at the same position on every page.
            band(heading, 48, [&](int y) {
                if (y < textHeight) {
                    icon(a.icon, mark, y, palette.accent);
                    left(a.name, afterIcon, y, palette.bright);
                } else left(origin, afterIcon, y - textHeight, muted(), small);
            });
            return true;
        }
        const bool stale = !strcmp(a.note, "Stale");
        const int length = strlen(a.name);
        const int room = edge - afterIcon - (*a.note ? int(strlen(a.note)) * small + 10 : 0);
        const bool split = length * (paired ? small : body) > room;
        const int advance = paired ? fit(length, split ? edge - afterIcon : room) : body;
        // A single reading leaves room for a second header line. Keep even
        // the longest account name at Body size, with the note on the right.
        char title[sizeof(a.name)];
        strcpy(title, a.name);
        const char* extra = "";
        if (!paired && length * body > edge - afterIcon) {
            int cut = (edge - afterIcon) / body;
            const char* space = strrchr(a.name, ' ');
            if (space && space != a.name && int(strlen(space + 1)) * body <= room)
                cut = space - a.name;
            title[cut] = 0;
            extra = a.name + cut + (a.name[cut] == ' ');
        }
        const int offset = split ? 20 : 0;
        band(heading, textHeight + offset, [&](int y) {
            if (y < textHeight) {
                icon(a.icon, mark, y, palette.accent);
                left(title, afterIcon, y, palette.bright, advance);
            }
            if (y < offset) return;
            if (*extra) left(extra, afterIcon, y - offset, palette.bright);
            if (stale) std::fill_n(line + (edge - 56) * density, 56 * density, palette.bright);
            right(a.note, edge - (stale ? 3 : 0), y - offset, stale ? palette.background : muted(), small);
        });
        return split;
    }

    uint16_t muted() const { return blend(palette.background, palette.foreground, 12); }

    // Decode only the helper's bounded display phrases. Unrecognized or wide
    // values remain readable text, never an inferred number or a clipped field.
    void detail(const Views::Row& row, int top, bool paired, const DateStyle& style) {
        const char* label = row.label;
        Detail data(row);
        const char *name = data.name, *context = data.context, *value = data.value;
        char dateLabel[32];
        if (name && !strcmp(name, "Busiest day") && strlen(value) == 10 && value[4] == '-' && value[7] == '-' &&
            strspn(value, "0123456789") == 4 && strspn(value + 5, "0123456789") == 2 &&
            strspn(value + 8, "0123456789") == 2) {
            tm date{};
            date.tm_year = atoi(value) - 1900;
            date.tm_mon = atoi(value + 5) - 1;
            date.tm_mday = atoi(value + 8);
            if (date.tm_mon >= 0 && date.tm_mon < 12 && date.tm_mday > 0 && date.tm_mday <= 31) {
                formatDate(dateLabel, date, style, true);
                value = dateLabel;
            }
        }
        const auto fg = palette.foreground, bright = palette.bright;
        if (name && *value) {
            const bool dollars = *value == '$';
            const char* digits = value + dollars;
            const int count = strlen(digits);
            const bool numeric = data.numeric();
            const int prefix = dollars ? metric : 0;
            const int room = contentWidth - count * metric - prefix - 12;
            const int length = strlen(name);
            if (paired && numeric && length * small <= room) {
                band(top, 46, [&](int y) {
                    const int dy = y - (*context ? 0 : 11);
                    if (dy >= 0 && dy < textHeight) left(name, margin - 1, dy, fg, fit(length, room));
                    if (y >= 22) left(context, margin - 1, y - 22, muted(), small);
                    if (y >= 7 && y < 39) number(digits, edge - count * metric, y - 7, false);
                    if (dollars && y >= 15 && y < 39)
                        right("$", edge - count * metric - 2, y - 15, bright);
                });
                return;
            }
            if (!paired && numeric && count * metric + prefix <= contentWidth) {
                band(116, textHeight, [&](int y) {
                    left(name, margin - 1, y, fg);
                    right(context, edge, y, muted(), small);
                });
                const bool large = count * hero + prefix <= contentWidth;
                band(153, 48, [&](int y) {
                    if (dollars && y >= 20 && y < 44) left("$", margin - 1, y - 20, fg);
                    if (large || (y >= 8 && y < 40)) number(digits, margin + prefix, y - (large ? 0 : 8), large);
                });
                return;
            }
            if (!paired || strlen(value) * small <= contentWidth) {
                band(top, textHeight, [&](int y) {
                    left(name, margin - 1, y, muted(), small);
                    right(context, edge, y, muted(), small);
                });
                if (!paired && strlen(value) * body > contentWidth) return lines(top + textHeight, value, bright);
                band(top + textHeight, textHeight, [&](int y) {
                    left(value, margin - 1, y, bright, fit(strlen(value)));
                });
                return;
            }
        }
        if (strlen(label) * body > contentWidth) lines(top, label, bright);
        else band(top + 12, textHeight, [&](int y) { left(label, margin - 1, y, bright); });
    }

    void agents(const Views::Page& page, const DateStyle& style) {
        const auto& a = *page.agent;
        const bool split = agentTitle(a, page.duo);
        for (int i = 0; i < (page.duo ? 2 : 1); ++i) {
            const int j = page.duo ? i : page.row;
            const auto& row = a.rows[j];
            if (row.left < 0) {
                const int top = split ? 120 + i * 56 : 108 + i * 62;
                detail(row, page.duo ? top : 132, page.duo, style);
                continue;
            }
            const int percent = used(row.left), marker = used(a.modelLeft[j]);
            char reset[16], countdown[32];
            resetLabel(reset, row.minutes());
            if (!page.duo) {
                focus(132, percent, Meter::Allowance, marker);
                snprintf(countdown, sizeof(countdown), "Resets in %s", reset);
                const char* footer = row.reset < 0 ? "Reset unknown" : countdown;
                if ((strlen(row.label) + strlen(footer) + 1) * small > contentWidth) {
                    caption(181, row.label, palette.foreground, small);
                    caption(205, footer, muted(), small);
                } else band(191, textHeight, [&](int y) {
                    left(row.label, margin - 1, y, palette.foreground, small);
                    right(footer, edge, y, muted(), small);
                });
                return;
            }
            const char* window = windowTitle(row.label);
            snprintf(countdown, sizeof(countdown), "in %s", reset);
            char value[8];
            snprintf(value, sizeof(value), "%d%%", percent);
            const int x = edge - int(strlen(value)) * metric;
            const int top = split ? 108 + i * 60 : 100 + i * 65;
            band(top, 46, [&](int y) {
                if (y < textHeight) left(window, margin - 1, y, palette.foreground, fit(strlen(window), x - margin - 8));
                if (y >= 22) left(row.reset < 0 ? "Reset --" : countdown, margin - 1, y - 22, muted(), small);
                if (y >= 6 && y < 38) number(value, x, y - 6, false);
            });
            track(top + 51, percent, Meter::Allowance, marker);
        }
    }

    void network(const Views::System& data, const Views::Page& page) {
        for (int i = 0; i < (page.duo ? 2 : 1); ++i) {
            const bool upload = page.duo ? i : page.row;
            const char* label = upload ? "Upload" : "Download";
            const int top = heading + i * 84;
            const int x = page.duo ? afterIcon : (side + 28 - int(strlen(label)) * body) / 2;
            band(top, textHeight, [&](int y) {
                icon(upload ? Up : Down, x - 22, y, palette.accent);
                left(label, x, y, palette.foreground);
            });
            char value[16];
            const char* unit = rateLabel(value, upload ? data.up : data.down);
            if (page.duo) {
                band(top + 32, 32, [&](int y) {
                    number(value, margin, y, false);
                    if (y >= 8) right(unit, edge, y - 8, muted(), small);
                });
            } else {
                const int start = (side - int(strlen(value)) * hero) / 2;
                band(108, 48, [&](int y) { number(value, start, y, true); });
                caption(184, unit, palette.foreground);
            }
        }
    }

    void system(const Views::System& data, const Views::Page& page) {
        if (page.kind == 2) return network(data, page);
        const auto fg = palette.foreground;
        char temp[16];
        snprintf(temp, sizeof(temp), "%d\xb0" "C", data.temp);
        if (!page.duo) {
            const bool cpu = page.kind == 0;
            const bool showTemp = cpu && data.temp >= 0;
            caption(heading, cpu ? "CPU" : "Memory", fg);
            focus(132, cpu ? data.cpu : data.ram, Meter::System);
            if (showTemp) caption(191, temp, fg);
            return;
        }
        for (int i = 0; i < 2; ++i) {
            const int percent = i ? data.ram : data.cpu;
            const int center = 91 + i * 77;
            char value[8];
            snprintf(value, sizeof(value), "%d%%", percent);
            band(center - 16, 32, [&](int y) {
                if (y >= 4 && y < 28) {
                    left(i ? "Memory" : "CPU", margin - 1, y - 4, fg);
                    if (!i && data.temp >= 0) left(temp, margin + 48, y - 4, muted(), small);
                }
                number(value, edge - metric * int(strlen(value)), y, false);
            });
            track(center + 26, percent, Meter::System);
        }
    }

    void outlook(const Views::Weather& data) {
        const auto sky = condition(data.code, data.night);
        char value[16];
        snprintf(value, sizeof(value), "%d\xb0%c", data.now, data.unit);
        const int width = int(strlen(value)) * metric;
        // Never wrap a city into the date or shrink the temperature to fit it.
        const bool showPlace = afterIcon + int(strlen(data.place)) * body + 8 <= edge - width;
        const int x = showPlace ? edge - width : (side - width + afterIcon) / 2;
        // Align the icon and city with the Overview allowance row.
        band(176, 32, [&](int y) {
            if (y >= 4 && y < 4 + textHeight) {
                icon(sky.icon, showPlace ? mark : x - (afterIcon - mark), y - 4, palette.accent);
                if (showPlace) left(data.place, afterIcon, y - 4, palette.foreground);
            }
            number(value, x, y, false);
        });
    }

    bool place(const char* label, bool align) {
        if (strlen(label) * (align ? small : body) > contentWidth) {
            lines(heading - textHeight / 2, label, palette.foreground, !align);
            return true;
        }
        if (align) band(heading, textHeight, [&](int y) {
            left(label, margin - 2, y, palette.bright, fit(strlen(label)));
        });
        else caption(heading, label, palette.foreground);
        return false;
    }

    void weather(const Views::Weather& data, bool duo) {
        const auto sky = condition(data.code, data.night);
        const auto fg = palette.foreground;
        char value[16];
        snprintf(value, sizeof(value), "%d\xb0%c", data.now, data.unit);
        const int length = strlen(value);
        // In Focus, give wide readings the full numeral size and put the
        // unit beside them as a separate label rather than shrinking the value.
        const bool separate = !duo && length > 4;
        const bool large = separate || length <= 4;
        const int width = separate ? (length - 2) * hero + 2 * body : length * (large ? hero : metric);
        const int gap = separate ? 8 : 20;
        const int x = duo ? margin - 3 : (side - width + 40 + gap) / 2;
        const int center = duo ? edge - 20 : x - gap - 20;
        const char unit[] = {'\xb0', data.unit, 0};
        if (separate) value[length - 2] = 0;
        place(data.place, duo);
        // Keep the 40px symbol and temperature on the same axis as System.
        band(132 - 25, 50, [&](int y) {
            glyph(assets::weather + (sky.icon - Clear) * 50 * 50 * samples / 2, 50, y, center - 25, palette.accent);
            if (separate && y >= 1 && y < 1 + textHeight)
                left(unit, x + width - 2 * body, y - 1, fg);
            const int row = y - (large ? 1 : 9);
            if (row >= 0 && row < (large ? 48 : 32)) number(value, x, row, large);
        });
        if (!duo) return caption(184, sky.label, fg);
        band(164, textHeight, [&](int y) { left(sky.label, margin - 1, y, fg); });
        char high[12], low[12];
        snprintf(high, sizeof(high), "%d\xb0", data.forecast[0].high);
        snprintf(low, sizeof(low), "%d\xb0", data.forecast[0].low);
        band(196, textHeight, [&](int y) {
            icon(Up, margin + 8, y, palette.accent);
            left(high, 48, y, fg);
            icon(Down, edge - 24 - int(strlen(low)) * body, y, palette.accent);
            right(low, edge + 2, y, fg);
        });
    }

    void forecast(const Views::Weather& data, const DateStyle& style) {
        const auto fg = palette.foreground;
        char label[32];
        snprintf(label, sizeof(label), "%s \xb7 \xb0%c", data.place, data.unit);
        const int stride = place(label, false) ? 40 : 44;
        tm date{};
        date.tm_wday = data.weekday;
        for (int i = 0; i < 3; ++i) {
            const auto& day = data.forecast[i];
            const auto sky = condition(day.code);
            char low[12], high[12];
            snprintf(low, sizeof(low), "%d\xb0", day.low);
            snprintf(high, sizeof(high), "%d\xb0", day.high);
            if (data.weekday >= 0) {
                formatDate(label, date, style);
                if (auto* end = strchr(label, ',')) *end = 0;
                date.tm_wday = (date.tm_wday + 1) % 7;
            } else strcpy(label, i == 0 ? "Today" : i == 1 ? "+1d" : "+2d");
            band(192 - (2 - i) * stride, textHeight, [&](int y) {
                left(label, margin, y, fg, data.weekday < 0 ? 10 : 12);
                icon(sky.icon, 89, y, palette.accent);
                right(low, 157, y, fg, fit(strlen(low), 50));
                right(high, edge, y, palette.bright, fit(strlen(high), 50));
            });
        }
    }
};
} // namespace

void Views::Row::title(char (&out)[27]) const {
    if (left >= 0) {
        strcpy(out, windowTitle(label));
        return;
    }
    const Detail detail(*this);
    if (detail.name) {
        strcpy(out, detail.name);
        if (detail.group == Detail::Activity || detail.group == Detail::Tokens) {
            strcat(out, " ");
            strcat(out, detail.context);
        }
        return;
    }
    // A scoped allowance is sent as "<scope> <percentage>% used".
    strcpy(out, label);
    if (auto* suffix = strstr(out, "% used")) {
        while (suffix > out && suffix[-1] >= '0' && suffix[-1] <= '9') --suffix;
        if (suffix > out && suffix[-1] == ' ') suffix[-1] = 0;
    }
}

const char* Views::Agent::modelOrigin() const {
    static const auto local = agentIcon("local");
    if (icon != local || rows[0].left >= 0 || rows[1].left >= 0 ||
        strlen(name) * body > edge - afterIcon) return nullptr;
    if (!strcmp(note, "Local*")) return "Local \xb7 Default";
    if (!strcmp(note, "Paired*")) return "Paired \xb7 Default";
    if (!strcmp(note, "Shared*")) return "Shared \xb7 Default";
    if (!strcmp(note, "Local") || !strcmp(note, "Paired") || !strcmp(note, "Shared")) return note;
    return nullptr;
}

bool Views::Agent::fitsPair() const {
    const size_t noteWidth = *note ? strlen(note) * small + 10 : 0;
    if (afterIcon + strlen(name) * body + noteWidth > edge && !modelOrigin()) return false;
    if (rows[0].left >= 0 || rows[1].left >= 0) {
        // Reserve 100% even at 0% so a refresh never changes the grouping.
        for (const auto& row : rows)
            if (row.left < 0 || strlen(windowTitle(row.label)) * body + 8 + 4 * metric > contentWidth)
                return false;
        return true;
    }
    const Detail first(rows[0]), second(rows[1]);
    return first.group == second.group && first.fits() && second.fits();
}

bool Views::Weather::fitsHighLow() const {
    // All supported condition labels and high/low pairs fit at Body size.
    // Reserve room for the 40px symbol and gap beside the full temperature.
    return strlen(place) * body <= contentWidth && now >= -9 && now <= 99;
}

uint8_t agentIcon(const char* id) {
    for (size_t i = 0; i < agentCount; ++i) {
#ifdef ARDUINO
        if (!strcmp_P(id, assets::agentIds[i])) return AgentStart + i;
#else
        if (!strcmp(id, assets::agentIds[i])) return AgentStart + i;
#endif
    }
    return AgentFallback;
}

void Palette::inferUrgent() {
    // Older manual presets have no desktop sync to supply the fifth role.
    urgent = bright;
    for (const auto& entry : assets::presets) {
        Palette p;
#ifdef ARDUINO
        memcpy_P(&p, &entry, sizeof(p));
#else
        p = entry;
#endif
        if (p.background == background && p.foreground == foreground && p.bright == bright && p.accent == accent) {
            urgent = p.urgent;
            return;
        }
    }
}

void Display::update(Panel& panel, const State& state) {
    const auto& v = state.views;
    if (!v.screenOn()) return;
    // RGB565 can collapse a custom theme's accent into its background.
    // Increase separation only when needed; never change the synced palette.
    auto c = state.colors;
    auto luma = [](uint16_t color) {
        return (int(color >> 11) * 60 + int((color >> 5) & 63) * 59 + int(color & 31) * 22) / 25;
    };
    const int base = luma(c.background);
    const uint16_t contrast = base < 125 ? 0xffff : 0;
    for (auto* role : {&c.foreground, &c.bright, &c.accent, &c.urgent}) {
        const auto original = *role;
        for (int alpha = 1; alpha <= 15 && abs(luma(*role) - base) < 76; ++alpha)
            *role = blend(original, contrast, alpha);
    }
    const bool initial = lastMinute == -2;
    const bool full = initial || font != state.font || c.background != palette.background ||
                      c.foreground != palette.foreground || c.bright != palette.bright ||
                      c.accent != palette.accent || c.urgent != palette.urgent;
    if (full) {
        font = state.font;
        palette = c;
        if (initial) panel.clear(c.background);
    }
    Frame frame{panel, line, palette, font};
    if (full && !initial) frame.cursor = 0; // Repaint in one pass on font/palette changes.
    const bool linkChanged = state.link != lastLink;
    const bool workspaceChanged = lastWorkspace != v.workspace;
    if (full || linkChanged || lastHost != state.host || lastSignal != state.signal ||
        lastAvailable != v.available() || workspaceChanged) {
        lastLink = state.link;
        lastHost = state.host;
        lastSignal = state.signal;
        lastAvailable = v.available();
        lastWorkspace = v.workspace;
        frame.bar(state);
    }

    enum Layout { Workspace, PairWeb, PairDesktop, Setup, Update, Installing };
    const Layout layout = state.ota.phase != OtaPhase::Idle ? Installing : state.otaKey[0] ? Update :
                          state.setupKey[0] ? Setup : !v.pairCode ? Workspace :
                          v.pairDesktop ? PairDesktop : PairWeb;
    const uint32_t progress = uint32_t(state.ota.phase) << 8 | state.ota.percent;
    const uint32_t content = layout == Workspace ? v.revision() : layout == Update ? state.otaIssued :
                             layout == Installing ? progress : v.pairCode;
    const bool styleChanged = memcmp(&lastDate, &state.date, sizeof(lastDate));
    const bool changed = full || layout != lastLayout || workspaceChanged ||
                         (layout != Installing && content != lastContent) || (v.workspace == 2 && styleChanged);
    if (!full && changed) frame.cursor = bodyTop;
    const int64_t minute = state.localMs < 0 ? -1 : state.localMs / 60000;
    const bool dateChanged = styleChanged || (minute < 0) != (lastMinute < 0) ||
                             (minute != lastMinute && minute / 1440 != lastMinute / 1440);
    if (layout == Installing) {
        const bool percentChanged = state.ota.percent != (lastContent & 0xff);
        if (changed) frame.caption(64, "Firmware update", c.bright);
        if (changed || content != lastContent) {
            const char* status = "Preparing";
            switch (state.ota.phase) {
            case OtaPhase::Staging: status = "Staging image"; break;
            case OtaPhase::VerifyStaged: status = "Checking image"; break;
            case OtaPhase::Snapshot: status = "Saving backup"; break;
            case OtaPhase::FinalVerify: status = "Final checks"; break;
            case OtaPhase::Rebooting: status = "Rebooting"; break;
            default: break;
            }
            char percent[5];
            snprintf(percent, sizeof(percent), "%u%%", unsigned(state.ota.percent));
            frame.band(112, textHeight, [&](int y) {
                frame.left(status, margin, y, c.foreground, small);
                frame.right(percent, edge, y, c.bright);
            });
        }
        if (changed || percentChanged) frame.track(148, state.ota.percent, Frame::Meter::System);
        if (changed) frame.caption(174, "Keep power on", c.foreground);
    } else if (layout == Update) {
        if (changed) {
            frame.caption(60, "Firmware update", c.foreground);
            for (int i = 0; i < 2; ++i) {
                char label[12];
                const char *line = state.otaKey + 10 * i;
                snprintf(label, sizeof(label), "%.5s %.5s", line, line + 5);
                frame.caption(104 + 32 * i, label, c.bright);
            }
            frame.caption(188, "Enter in Omarchy", c.foreground);
        }
    } else if (layout == Setup) {
        if (changed) {
            char label[32];
            frame.caption(56, "Join setup Wi-Fi", c.foreground);
            frame.caption(82, state.setupName, c.bright);
            frame.caption(108, state.setupKey, c.bright);
            frame.caption(134, "http://192.168.4.1", c.foreground);
            if (v.pairCode) {
                snprintf(label, sizeof(label), "%06u", unsigned(v.pairCode));
                frame.digits(164, label);
            } else frame.caption(174, "Choose Wi-Fi on phone", c.bright);
        }
    } else if (layout == PairWeb || layout == PairDesktop) {
        if (changed) {
            char label[12];
            snprintf(label, sizeof(label), "%06u", unsigned(v.pairCode));
            frame.caption(65, v.pairDesktop ? "Pair Omarchy" : "Pair web remote", c.foreground);
            frame.digits(102, label);
            if (!v.pairDesktop && *state.address) {
                char url[24];
                snprintf(url, sizeof(url), "http://%s", state.address);
                frame.caption(178, url, c.foreground);
            }
        }
    } else if (v.workspace == 1) {
        const bool timeChanged = minute != lastMinute || state.hour12 != lastHour12;
        if (changed || timeChanged || dateChanged || linkChanged) {
            const auto page = v.current();
            if (changed || timeChanged)
                frame.clock(page.kind ? 56 : 88, minute, state.hour12);
            if (changed || dateChanged || (minute < 0 && linkChanged))
                frame.date(page.kind ? 116 : 152, minute, state.link, state.date);
            if (!page.kind && (changed || linkChanged)) {
                const char* label = lastLink == Link::Joining ? "Connecting..." :
                                    lastLink == Link::Retrying ? "Reconnecting..." : "";
                frame.caption(191, label, blend(c.background, c.foreground, 11));
            }
            if (changed && page.kind == 1) frame.summary(*page.agent);
            if (changed && page.kind == 2) frame.outlook(v.weather);
        }
    } else if (changed || (v.workspace == 4 && dateChanged)) {
        const auto page = v.current();
        if (v.workspace == 2) frame.agents(page, state.date);
        else if (v.workspace == 3) frame.system(v.system, page);
        else if (page.kind == 1) frame.forecast(v.weather, state.date);
        else if (changed) frame.weather(v.weather, page.duo);
    }
    lastDate = state.date;
    if (frame.cursor >= 0) frame.band(side, 0, [](int) {});
    lastMinute = minute;
    lastHour12 = state.hour12;
    lastLayout = layout;
    lastContent = content;
}
} // namespace tv
