#pragma once

#include "views.h"
#include "date.h"

#include <stdint.h>

namespace tv {
// All layout coordinates stay in TV pixels. Only the desktop renderer
// can use higher-density masks and scanlines.
constexpr int side = 240;
#ifdef OMAVIBETV_HIDPI
constexpr int density = 2;
#else
constexpr int density = 1;
#endif
constexpr int rasterSide = side * density;

constexpr uint16_t rgb565(uint32_t rgb) {
    return ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f);
}

struct Palette {
    uint16_t background = rgb565(0x1a1b26);
    uint16_t foreground = rgb565(0xa9b1d6);
    uint16_t bright = rgb565(0xc0caf5);
    uint16_t accent = rgb565(0x7aa2f7);
    uint16_t urgent = rgb565(0xf7768e);
    void inferUrgent(); // Four-role profiles predate the warning color.
};

enum class Link : uint8_t { Offline, Joining, Online, Retrying };

enum class Font : uint8_t { JetBrains, Adwaita, Liberation, Count };
enum class Host : uint8_t { None, Usb, Desktop };

enum class OtaPhase : uint8_t { Idle, Preparing, Staging, VerifyStaged, Snapshot, FinalVerify, Rebooting };
struct OtaProgress {
    OtaPhase phase = OtaPhase::Idle;
    uint8_t percent = 0;
};

// Only deliberate remote edits schedule writes. Keep the stage separate from
// live values: a USB command or desktop sync can arrive during the quiet period.
struct DisplayEdits {
    enum Field { Brightness = 1, Rotation = 2, Theme = 4, Clock = 8, Typeface = 16, Lock = 32 };
    uint8_t fields = 0, brightness = 0, rotation = 0, clock = 0;
    int8_t fontOverride = -1;
    bool follow = true, hour12 = false, lockFollow = true, failed = false;
    Font font = Font::JetBrains;
    Palette colors;
    Navigation navigation;
    Intervals resume{};
    uint8_t changedIntervals = 0;
    uint32_t changed = 0;
};

struct State {
    DisplayEdits edits;
    void stage(uint8_t fields) {
        if (fields & DisplayEdits::Brightness) edits.brightness = brightness;
        if (fields & DisplayEdits::Rotation) {
            edits.rotation = views.rotation;
            edits.navigation = views.navigation;
            edits.resume = views.resumeIntervals;
        }
        if (fields & DisplayEdits::Theme) { edits.follow = follow; edits.colors = colors; }
        if (fields & DisplayEdits::Clock) { edits.clock = clock; edits.hour12 = hour12; }
        if (fields & DisplayEdits::Typeface) { edits.fontOverride = fontOverride; edits.font = font; }
        if (fields & DisplayEdits::Lock) edits.lockFollow = views.lockFollow;
        edits.fields |= fields;
        edits.changed = lastTick;
    }
    Views views;
    DateStyle date{};
    char zone[81]{};
    // Desktop values continue to refresh behind manual overrides.
    Palette desktopColors;
    Font desktopFont = Font::JetBrains;
    bool desktop12 = false;
    bool follow = true;
    uint8_t clock = 0;
    int8_t fontOverride = -1;
    char otaKey[21]{}; // RAM only, never included in status or preview
    uint32_t otaIssued = 0;
    OtaProgress ota;
    char setupKey[13]{};
    char setupName[20]{};
    char address[16]{};
    Font font = Font::JetBrains;
    uint8_t signal = 0;
    Host host = Host::None;
    uint32_t contacted = 0;

    void contact(Host source) {
        host = source;
        contacted = lastTick;
    }
    Palette colors;
    uint8_t brightness = 20;
    bool hour12 = false;
    int64_t localMs = -1; // No battery-backed clock: never display a guessed time.
    uint32_t lastTick = 0;
    int offsetMinutes = 0;
    bool clockChanged = false;
    Link link = Link::Offline;

    void tick(uint32_t now) {
        if (localMs >= 0)
            localMs += uint32_t(now - lastTick); // millis() wraps after ~49.7 days
        lastTick = now;
        views.tick(now);
        if (uint32_t(now - contacted) >= (host == Host::Usb ? 3000u : 75000u))
            host = Host::None;
    }
};

// A band is always full width. Only desktop sinks keep a complete image.
struct Panel {
    virtual void clear(uint16_t color) = 0;
    virtual void beginBand(int y, int height) = 0;
    virtual void row(const uint16_t* pixels) = 0;
    virtual void endBand() = 0;
};

class Display {
  public:
    void update(Panel& panel, const State& state);

  private:
    alignas(4) uint16_t line[rasterSide];
    Palette palette;
    int32_t lastMinute = -2; // local minutes through 2099 fit in 27 bits.
    uint32_t lastContent = 0;
    DateStyle lastDate{};
    uint8_t lastWorkspace = 0, lastAvailable = 0, lastLayout = 0;
    bool lastHour12 = false;
    Link lastLink = Link::Offline;
    Host lastHost = Host::None;
    Font font = Font::JetBrains;
    uint8_t lastSignal = 0;
};
} // namespace tv
