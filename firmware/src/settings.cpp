#include "settings.h"
#include <algorithm>
#include <cstring>
#ifdef ARDUINO
#include <Arduino.h>
#include <Crypto.h>
#include <flash_hal.h>
#else
#include <openssl/sha.h>
#endif

namespace tv {
Digest digest(const void *data, size_t size) {
    Digest result{};
#ifdef ARDUINO
    experimental::crypto::SHA256::hash(data, size, result.data());
#else
    SHA256(static_cast<const unsigned char *>(data), size, result.data());
#endif
    return result;
}

namespace {
constexpr uint32_t legacy = 0x4f565401, previous = 0x4f565402, workspaces = 0x4f565403,
                   urgentColor = 0x4f565404, flow = 0x4f565405, version = 0x4f565406;
struct Record {
    uint32_t format;
    Join network;
    struct { uint16_t background, foreground, bright, accent; } colors;
    uint8_t level, hour12, font, reserved; // 0.3.0 wrote zero (JetBrains) here.
    // With layout 1 this was the checksum over the first 260 bytes.
    Digest phone;
    DateStyle date;
    uint8_t rotation, follow, clock;
    int8_t fontOverride;
    // Layout 2's checksum started here.
    WorkspaceSettings prefs;
    // Keep the entire layout 3 prefix intact. Flash writes use 32-bit words.
    uint16_t urgent, padding;
    Intervals resume;
    uint8_t lockFollow, reserved5[3];
    Navigation navigation;
    Digest checksum;
};
static_assert(offsetof(Record, phone) == 260 && offsetof(Record, prefs) == 300 &&
              offsetof(Record, urgent) == 312 && offsetof(Record, resume) == 316 &&
              offsetof(Record, navigation) == 324 && offsetof(Record, checksum) == 360 && sizeof(Record) == 392);

#ifdef ARDUINO
// Refuse any other linker layout rather than risking the adjacent RF sector.
constexpr uint32_t offset = 0x3fb000;
bool layout() {
    return EEPROM_start == 0x40200000 + offset && FS_end <= EEPROM_start &&
           SPI_FLASH_SEC_SIZE == 4096 && ESP.getFlashChipRealSize() == 0x400000;
}
bool readRecord(Record &r) {
    return layout() && ESP.flashRead(offset, reinterpret_cast<uint32_t *>(&r), sizeof(r));
}
bool replaceRecord(Record *r) {
    return layout() && ESP.flashEraseSector(offset / SPI_FLASH_SEC_SIZE) &&
           (!r || ESP.flashWrite(offset, reinterpret_cast<uint32_t *>(r), sizeof(*r)));
}
#else
// Same record and readback checks, with disposable storage in host tests.
Record memory{};
unsigned writes = 0;
bool dropWrite = false;
bool readRecord(Record &r) { r = memory; return true; }
bool replaceRecord(Record *r) {
    ++writes;
    if (dropWrite) {
        dropWrite = false;
        return true; // Simulate flash reporting success but retaining the old record.
    }
    if (r) memory = *r;
    else std::fill_n(reinterpret_cast<uint8_t *>(&memory), sizeof(memory), 0xff);
    return true;
}
#endif

bool valid(const Record &r) {
    for (uint8_t i = 0; i < 4; ++i) {
        auto p = r.prefs[i];
        if (!p.valid(i + 1) || !r.resume[i] || (p.interval && p.interval != r.resume[i])) return false;
        p.interval = r.resume[i];
        if (!p.valid(i + 1)) return false;
    }
    const auto& nav = r.navigation;
    if (nav.target < 1 || nav.target > 4 || nav.rotateViews > 1 || nav.reserved ||
        (nav.workspaceSeconds != 5 && nav.workspaceSeconds != 10 &&
         nav.workspaceSeconds != 30 && nav.workspaceSeconds != 60) ||
        (r.rotation && (nav.rotateViews || r.rotation != nav.workspaceSeconds))) return false;
    if (r.lockFollow > 1 || r.follow > 1 || (r.clock && r.clock != 12 && r.clock != 24) ||
        r.fontOverride < -1 || r.fontOverride >= int(Font::Count) ||
        r.date.language[2] || r.date.order > 2 ||
        (r.rotation && r.rotation != 5 && r.rotation != 10 && r.rotation != 30 && r.rotation != 60))
        return false;
    const auto &n = r.network;
    if (r.level < 5 || r.level > 100 || r.hour12 > 1 || r.font >= uint8_t(Font::Count)) return false;
    // A deliberate network removal leaves a checksummed display-only record.
    if (!n.ssid[0]) {
        const Join empty{};
        return r.reserved == 1 && !memcmp(&n, &empty, sizeof(n)) && r.phone == Digest{};
    }
    return !n.ssid[32] && !n.key[64] && strlen(n.key) >= 8 &&
           !n.device[32] && strspn(n.device, "0123456789abcdef") == 32 && n.zone[0] && !n.zone[80];
}

// Verify the original bytes before filling missing fields. Migration stays in
// RAM until the next explicit change; boot must not erase the EEPROM sector.
bool decode(Record &r) {
    size_t size;
    switch (r.format) {
        case legacy: size = offsetof(Record, phone); break;
        case previous: size = offsetof(Record, prefs); break;
        case workspaces: size = offsetof(Record, urgent); break;
        case urgentColor: size = offsetof(Record, resume); break;
        case flow: size = offsetof(Record, navigation); break;
        case version: size = offsetof(Record, checksum); break;
        default: return false;
    }
    const auto *bytes = reinterpret_cast<const uint8_t *>(&r);
    if (memcmp(bytes + size, digest(&r, size).data(), sizeof(Digest))) return false;
    if (r.format == legacy) {
        r.phone = {};
        r.date = DateStyle{};
        r.rotation = r.clock = 0;
        r.follow = 1;
        r.fontOverride = -1;
    }
    if (r.format < urgentColor) {
        if (r.format != workspaces) r.prefs = defaultWorkspaces;
        const auto& c = r.colors;
        Palette p{c.background, c.foreground, c.bright, c.accent};
        p.inferUrgent();
        r.urgent = p.urgent;
        r.padding = 0;
    }
    if (r.format < flow) {
        r.lockFollow = 1;
        r.resume = defaultResume;
        for (size_t i = 0; i < r.resume.size(); ++i)
            if (r.prefs[i].interval) r.resume[i] = r.prefs[i].interval;
        memset(r.reserved5, 0, sizeof(r.reserved5));
    }
    if (r.format < version) {
        r.navigation = {};
        if (r.rotation) r.navigation.workspaceSeconds = r.rotation;
        else r.navigation.rotateViews = r.prefs[0].interval != 0;
        r.format = version;
    }
    return valid(r);
}

bool readProfile(Record &r) {
    if (readRecord(r) && decode(r)) return true;
    r.network.clear();
    return false;
}
} // namespace

#ifndef ARDUINO
unsigned profileWritesForTest() { return writes; }
void dropProfileWriteForTest() { dropWrite = true; }
uint8_t *profileBytesForTest() { return reinterpret_cast<uint8_t *>(&memory); }

void seedPreviousProfileForTest(const Join &join) {
    std::fill_n(reinterpret_cast<uint8_t *>(&memory), sizeof(memory), 0xff);
    memory.format = legacy;
    memory.network = join;
    const Palette c;
    memory.colors = {c.background, c.foreground, c.bright, c.accent};
    memory.level = 50;
    memory.hour12 = 1;
    memory.font = 0;
    memory.reserved = 0;
    memory.phone = digest(&memory, 260);
}

void corruptProfileForTest(size_t byte) {
    reinterpret_cast<uint8_t *>(&memory)[byte] ^= 1;
}
#endif

bool loadProfile(Join &network, State &state, Digest *phone) {
    Record r{};
    if (!readProfile(r)) return false;
    network = r.network;
    const auto& c = r.colors;
    state.colors = {c.background, c.foreground, c.bright, c.accent, r.urgent};
    state.brightness = r.level;
    state.hour12 = r.hour12;
    state.desktopFont = state.font = Font(r.font);
    state.desktopColors = state.colors;
    state.desktop12 = state.hour12;
    if (phone) *phone = r.phone;
    state.date = r.date;
    state.views.rotation = r.rotation;
    state.follow = r.follow;
    state.clock = r.clock;
    state.fontOverride = r.fontOverride;
    state.views.prefs = r.prefs;
    state.views.resumeIntervals = r.resume;
    state.views.lockFollow = r.lockFollow;
    state.views.restoreNavigation(r.navigation);
    state.edits = {};
    r.network.clear();
    return true;
}

static bool writeRecord(Record &r) {
    // A shorter Wi-Fi replacement must not save the previous string's tail.
    // Normalize older profiles on their next write, never just for booting.
    auto clearTail = [](auto &field) {
        auto end = field + sizeof(field);
        std::fill(std::find(field, end, '\0'), end, '\0');
    };
    clearTail(r.network.ssid);
    clearTail(r.network.key);
    r.checksum = digest(&r, offsetof(Record, checksum));
    const Digest expected = r.checksum;
    const bool written = valid(r) && replaceRecord(&r);
    r.network.clear();
    const bool ok = written && readRecord(r) && r.checksum == expected &&
                    digest(&r, offsetof(Record, checksum)) == expected;
    r.network.clear();
    return ok;
}

bool saveProfile(const Join &network, const State &state, const Digest &phone) {
    if (state.link != Link::Online) return false;
    const auto& c = state.colors;
    Record r{version, network, {c.background, c.foreground, c.bright, c.accent},
             state.brightness, uint8_t(state.hour12),
             uint8_t(state.font), 0, phone, state.date, state.views.rotation,
             uint8_t(state.follow), state.clock, state.fontOverride, state.views.prefs, c.urgent, 0,
             state.views.resumeIntervals, uint8_t(state.views.lockFollow), {}, state.views.navigation, {}};
    if (r.rotation) r.navigation.workspaceSeconds = r.rotation;
    for (size_t i = 0; i < r.resume.size(); ++i)
        if (r.prefs[i].interval) r.resume[i] = r.prefs[i].interval;
    return writeRecord(r);
}

// Merge into the most recent verified profile, not a stale copy of credentials
// or workspace preferences. No erase for an unchanged or reverted gesture.
static bool saveEdits(const DisplayEdits &e) {
    Record r{};
    if (!readProfile(r)) return false;
    const auto before = digest(&r, offsetof(Record, checksum));
    if (e.fields & DisplayEdits::Brightness) r.level = e.brightness;
    if (e.fields & DisplayEdits::Rotation) {
        r.rotation = e.rotation;
        r.navigation = e.navigation;
        for (int i = 0; i < 4; ++i) {
            if (!(e.changedIntervals & (1 << i))) continue;
            r.resume[i] = e.resume[i];
            if (r.prefs[i].interval) r.prefs[i].interval = e.resume[i];
        }
    }
    if (e.fields & DisplayEdits::Lock) r.lockFollow = e.lockFollow;
    if (e.fields & DisplayEdits::Theme) {
        r.follow = e.follow;
        r.colors = {e.colors.background, e.colors.foreground, e.colors.bright, e.colors.accent};
        r.urgent = e.colors.urgent;
    }
    if (e.fields & DisplayEdits::Clock) { r.clock = e.clock; r.hour12 = e.hour12; }
    if (e.fields & DisplayEdits::Typeface) { r.fontOverride = e.fontOverride; r.font = uint8_t(e.font); }
    if (digest(&r, offsetof(Record, checksum)) != before) return writeRecord(r);
    r.network.clear();
    return true;
}

bool flushDisplayEdits(State &state, bool immediate) {
    auto &e = state.edits;
    if (e.fields && (immediate || state.lastTick - e.changed >= 750)) {
        e.failed = !saveEdits(e);
        e.changedIntervals = 0;
        e.fields = 0; // No automatic retries after a storage failure.
    }
    return !e.failed;
}

bool saveWorkspace(uint8_t target, const WorkspacePrefs &prefs, const Bookmark* held) {
    if (!prefs.valid(target)) return false;
    Record r{};
    if (!readProfile(r)) return false;
    auto &saved = r.prefs[target - 1];
    if (saved.layout == prefs.layout && saved.interval == prefs.interval && saved.visible == prefs.visible) {
        r.network.clear();
        return true;
    }
    if (held) r.navigation.selected[target - 1] = *held;
    saved = prefs;
    if (prefs.interval) r.resume[target - 1] = prefs.interval;
    return writeRecord(r);
}

bool saveAccess(const Digest &desktop, const Digest &phone) {
    Record r{};
    if (!readProfile(r)) return false;
    r.network.verifier = desktop;
    r.phone = phone;
    return writeRecord(r);
}

bool forgetNetwork() {
    Record r{};
    if (!readProfile(r)) return false;
    r.network.clear();
    r.phone = {};
    r.reserved = 1;
    return writeRecord(r);
}

bool blankProfile() {
    Record r{};
    bool ok = readRecord(r);
    const auto *bytes = reinterpret_cast<const uint8_t *>(&r);
    for (size_t i = 0; i < sizeof(r); ++i) ok &= bytes[i] == 0xff;
    r.network.clear();
    return ok;
}
bool forgetProfile() { return replaceRecord(nullptr) && blankProfile(); }
} // namespace tv
