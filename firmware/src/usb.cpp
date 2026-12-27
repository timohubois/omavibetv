#include "usb.h"

#include <ArduinoJson.h>
#include <string.h>

namespace tv {
namespace {
bool hex(const char *s, size_t n) {
    return s && strlen(s) == n && strspn(s, "0123456789abcdef") == n;
}

bool decode(const char *s, char *out, size_t min, size_t max) {
    const size_t n = s ? strlen(s) : 0;
    if (n < 2 * min || n > 2 * max || n % 2 || !hex(s, n))
        return false;
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; i < n; i += 2) {
        const int c = digit(s[i]) * 16 + digit(s[i + 1]);
        if (c < 32 || c == 127)
            return false;
        *out++ = char(c);
    }
    *out = 0;
    return true;
}

bool color(JsonVariantConst field, uint16_t &out) {
    const char *s = field.as<const char *>();
    if (!s || s[0] != '#' || strlen(s) != 7)
        return false;
    uint32_t value = 0;
    for (int i = 1; i <= 6; ++i) {
        char c = s[i];
        value <<= 4;
        if (c >= '0' && c <= '9')
            value |= c - '0';
        else if (c >= 'a' && c <= 'f')
            value |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            value |= c - 'A' + 10;
        else
            return false;
    }
    out = rgb565(value);
    return true;
}

} // namespace

bool decodeNetwork(JsonObjectConst doc, NetworkChange& next) {
    if (doc.size() != 5 || !doc["tz"].is<int>() || doc["tz"].as<int>() < -720 || doc["tz"].as<int>() > 840)
        return false;
    next.offset = doc["tz"];
    return decode(doc["ssid"], next.ssid, 1, 32) && decode(doc["key"], next.key, 8, 63);
}

static bool preferences(JsonObjectConst doc, State& state, bool persist) {
    const bool follow = doc.containsKey("follow"), clock = doc.containsKey("clock");
    const bool font = doc.containsKey("fontOverride"), colors = doc.containsKey("colors");
    const bool lock = doc.containsKey("lockFollow");
    if (doc.size() <= 2 || doc.size() != size_t(2 + follow + clock + font + colors + lock) ||
        (lock && !doc["lockFollow"].is<bool>()) ||
        (follow && !doc["follow"].is<bool>()) ||
        (clock && (!doc["clock"].is<int>() || (doc["clock"] != 0 && doc["clock"] != 12 && doc["clock"] != 24))) ||
        (font && (!doc["fontOverride"].is<int>() || doc["fontOverride"].as<int>() < -1 || doc["fontOverride"].as<int>() > 2)))
        return false;
    if (colors) {
        const char* text = doc["colors"];
        if (!follow || doc["follow"] != false || !(hex(text, 30) || hex(text, 24))) return false;
        uint16_t *roles[] = {&state.colors.background, &state.colors.foreground,
                             &state.colors.bright, &state.colors.accent};
        for (auto role : roles) {
            char rgb[7]{};
            memcpy(rgb, text, 6);
            *role = rgb565(strtoul(rgb, nullptr, 16));
            text += 6;
        }
        if (*text) state.colors.urgent = rgb565(strtoul(text, nullptr, 16));
        else state.colors.inferUrgent();
    }
    if (follow) {
        state.follow = doc["follow"];
        if (state.follow) state.colors = state.desktopColors;
    }
    if (clock) {
        state.clock = doc["clock"];
        state.hour12 = state.clock ? state.clock == 12 : state.desktop12;
    }
    if (font) {
        state.fontOverride = doc["fontOverride"];
        state.font = state.fontOverride < 0 ? state.desktopFont : Font(state.fontOverride);
    }
    if (lock) {
        state.views.lockFollow = doc["lockFollow"].as<bool>();
        if (!state.views.lockFollow) state.views.desktopLocked = false;
    }
    if (persist) state.stage((follow ? DisplayEdits::Theme : 0) | (clock ? DisplayEdits::Clock : 0) |
                             (font ? DisplayEdits::Typeface : 0) | (lock ? DisplayEdits::Lock : 0));
    return true;
}

void Join::clear() {
    volatile char *bytes = reinterpret_cast<volatile char *>(this);
    for (size_t i = 0; i < sizeof(*this); ++i)
        bytes[i] = 0;
}

Reply request(const char *line, State &state, Join *join) {
    // All supported commands are flat objects. Never parse a second frame,
    // escapes or nested structures.
    const size_t n = strlen(line);
    if (!n || n > (join ? 511u : 255u) || line[0] != '{' || line[n - 1] != '}' ||
        strpbrk(line + 1, "{\\\r\n") || strchr(line, '}') != line + n - 1)
        return Reply::Invalid;
    StaticJsonDocument<768> doc;
    if (deserializeJson(doc, line, DeserializationOption::NestingLimit(1)) ||
        doc["kind"] != "request")
        return Reply::Invalid;
    if (join && doc["op"] == "join" && doc.size() == 7) {
        const char *token = doc["token"];
        const char *device = doc["device"];
        const char *zone = doc["zone"];
        join->clear();
        if (!hex(token, 64) || !hex(device, 32) || !zone || !*zone || strlen(zone) > 80 ||
            zone[strspn(
                zone, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-,:./<>")] ||
            !decode(doc["ssid"], join->ssid, 1, 32) || !decode(doc["key"], join->key, 8, 64) ||
            (strlen(join->key) == 64 && !hex(join->key, 64))) {
            join->clear();
            return Reply::Invalid;
        }
        join->verifier = digest(token, 64);
        strcpy(join->device, device);
        strcpy(join->zone, zone);
        return Reply::Join;
    }
    if (join && doc["op"] == "invite" && doc.size() == 2)
        return Reply::Invite;
    if (join && doc["op"] == "saveWifi" && doc.size() == 2)
        return Reply::Save;
    if (join && doc["op"] == "forgetWifi" && doc.size() == 2)
        return Reply::Forget;
    if (join && doc["op"] == "disconnect" && doc.size() == 2)
        return Reply::Disconnect;
    if (join && doc["op"] == "status" && doc.size() == 2)
        return Reply::Applied;
    if (doc["op"] == "hello" && doc.size() == 2)
        return Reply::Hello;
    if (doc["op"] == "preferences")
        return preferences(doc.as<JsonObjectConst>(), state, !join) ? Reply::Applied : Reply::Invalid;
    if (doc["op"] == "sync" && (doc.size() == 5 || doc.size() == 7 || doc.size() == 8) && doc["epoch"].is<uint32_t>() &&
        doc["offsetMinutes"].is<int>() && doc["hour12"].is<bool>()) {
        const uint32_t epoch = doc["epoch"];
        const int offset = doc["offsetMinutes"];
        if (epoch < 946684800 || epoch >= 4102444800u || offset < -720 || offset > 840)
            return Reply::Invalid;
        if (doc.size() >= 7) {
            const char *zone = doc["zone"];
            if (doc.size() == 8 && (!zone || !*zone || strlen(zone) > 80 ||
                zone[strspn(zone, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-,:./<>")]))
                return Reply::Invalid;
            const char *lang = doc["language"];
            if (!lang || strlen(lang) != 2 || strspn(lang, "abcdefghijklmnopqrstuvwxyz") != 2 ||
                !doc["order"].is<uint8_t>() || doc["order"] > 2) return Reply::Invalid;
            if (zone) strcpy(state.zone, zone);
            strcpy(state.date.language, lang);
            state.date.order = doc["order"];
        }
        state.clockChanged = true;
        state.offsetMinutes = offset;
        state.localMs = (int64_t(epoch) + offset * 60) * 1000;
        state.desktop12 = doc["hour12"].as<bool>();
        if (!state.clock) state.hour12 = state.desktop12;
        return Reply::Applied;
    }
    if (doc["op"] == "brightness" && doc.size() == 3 && doc["percent"].is<uint8_t>() &&
        doc["percent"].as<uint8_t>() <= 100) {
        state.brightness = doc["percent"].as<uint8_t>();
        if (state.brightness >= 5) state.stage(DisplayEdits::Brightness);
        return Reply::Applied;
    }
    if (doc["op"] == "palette" && doc.size() == size_t(6 + doc.containsKey("font") + doc.containsKey("urgent"))) {
        auto font = state.font;
        if (doc.containsKey("font")) {
            if (!doc["font"].is<uint8_t>() || doc["font"].as<uint8_t>() >= uint8_t(Font::Count))
                return Reply::Invalid;
            font = Font(doc["font"].as<uint8_t>());
        }
        Palette next;
        if (!color(doc["background"], next.background) ||
            !color(doc["foreground"], next.foreground) ||
            !color(doc["bright_foreground"], next.bright) || !color(doc["accent"], next.accent))
            return Reply::Invalid;
        if (doc.containsKey("urgent")) {
            if (!color(doc["urgent"], next.urgent)) return Reply::Invalid;
        } else next.inferUrgent();
        state.desktopFont = font;
        state.desktopColors = next;
        if (state.fontOverride < 0) state.font = font;
        if (state.follow) state.colors = next;
        return Reply::Applied;
    }
    if (!state.views.apply(doc.as<JsonObjectConst>(), state.localMs)) return Reply::Invalid;
    if (!join && doc["op"] == "view" && !(doc.size() == 3 && doc.containsKey("power"))) {
        if (doc["mode"] == 1 && doc.containsKey("seconds"))
            state.edits.changedIntervals |= 1 << (state.views.workspace - 1);
        state.stage(DisplayEdits::Rotation);
    }
    return Reply::Applied;
}
Reply Usb::feed(char byte, State &state, Join *join) {
    if (byte != '\n') {
        if (used >= sizeof(buffer) - 1 || byte == '\0' || byte == '\\')
            discard = true;
        if (!discard)
            buffer[used++] = byte;
        return Reply::None;
    }
    if (used && buffer[used - 1] == '\r')
        --used;
    buffer[used] = '\0';
    const Reply reply = discard ? Reply::Invalid
                        : used  ? request(buffer, state, join)
                                : Reply::None;
    if (join) {
        volatile char *p = buffer;
        for (unsigned i = 0; i < used; ++i)
            p[i] = 0;
    }
    used = 0;
    discard = false;
    return reply;
}
} // namespace tv
