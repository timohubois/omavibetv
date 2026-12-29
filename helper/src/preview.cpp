#include "preview.hpp"
#include "display.h"

#include <glib.h>
#include <png.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include "private_pipe.hpp"
#include <memory>
#include <unistd.h>
#include <vector>

namespace tv {
namespace {
constexpr auto invalid = "invalid_preview";

Json snapshot() {
    privatePipe(STDIN_FILENO);
    privatePipe(STDOUT_FILENO);
    char buffer[16 * 1024 + 1];
    const std::string_view line(buffer, std::fread(buffer, 1, sizeof(buffer), stdin));
    require(std::feof(stdin) && line.ends_with('\n') && line.find('\n') == line.size() - 1 &&
                line.find('\0') == line.npos, invalid);
    // Only the envelope, its card list and the two flat frames are allowed.
    auto data = Json::parse(line, [](int depth, Json::parse_event_t, Json& value) {
        require(depth <= 2, invalid);
        if (value.is_string())
            require(value.get_ref<const std::string&>().find('\0') == std::string::npos, invalid);
        return true;
    });
    require(data.is_object() && (data.size() == 17 || (data.size() == 18 && data.contains("viewCount"))), invalid);
    return data;
}

unsigned number(const Json& value, unsigned max) {
    require(value.is_number_unsigned() && value.get<uint64_t>() <= max, invalid);
    return value.get<unsigned>();
}

// Feed the same bounded requests through the same parser as the device.
void apply(Views& views, const Json& frame, int64_t localMs = -1) {
    auto body = frame.dump();
    // A weather request can include both weekday and night (nine fields).
    StaticJsonDocument<JSON_OBJECT_SIZE(9)> doc;
    require(body.size() <= 255 && !deserializeJson(doc, body.data(), body.size()) &&
                views.apply(doc.as<JsonObjectConst>(), localMs), invalid);
}

void replay(Views& views, const Json& data, int64_t localMs) {
    for (const auto* name : {"layouts", "intervals", "visible"})
        require(data.at(name).is_array() && data.at(name).size() == 4, invalid);
    for (unsigned i = 0; i < 4; ++i) {
        WorkspacePrefs setting{uint8_t(number(data.at("layouts")[i], 2)),
                               uint8_t(number(data.at("intervals")[i], 30)),
                               uint8_t(number(data.at("visible")[i], 7))};
        require(setting.valid(i + 1), invalid);
        views.configure(i + 1, setting);
    }
    const auto& cards = data.at("agents");
    require(cards.is_array() && cards.size() <= 64, invalid);
    for (size_t i = 0; i < cards.size(); ++i) {
        require(cards[i].is_string(), invalid);
        apply(views, {{"kind", "request"}, {"op", "agents"}, {"batch", 1},
                      {"at", i}, {"of", cards.size()}, {"a", cards[i]}});
    }
    // Age only the delivered cards. Don't advance the selected page or rotation.
    views.power = false;
    views.tick(number(data.at("agentAge"), 90) * 1000);
    views.power = true;
    for (const auto* op : {"system", "weather"}) {
        const auto& frame = data.at(op);
        if (frame.is_null()) continue;
        require(frame.is_object() && !frame.contains("clear") && frame.at("op") == op, invalid);
        apply(views, frame, localMs);
    }
    apply(views, {{"kind", "request"}, {"op", "view"}, {"workspace", data.at("workspace")}});
    number(data.at("agentPage"), 32);
    // Auto normally suppresses the standalone clock when summaries fit.
    // The device retains it if it was explicitly selected before data arrived.
    if (data.contains("viewCount")) {
        const auto count = number(data.at("viewCount"), 128);
        if (views.workspace == 1 && !views.prefs[0].layout && count == unsigned(views.viewCount()) + 1) {
            views.prefs[0].layout = 2;
            views.prefs[0].visible |= 1;
            views.reconcile();
        }
        require(count == views.viewCount(), invalid);
    }
    const auto page = number(data.at("viewIndex"), views.viewCount());
    require(page > 0, invalid);
    for (unsigned i = 1; i < page; ++i)
        apply(views, {{"kind", "request"}, {"op", "view"}, {"target", views.workspace}, {"viewStep", 1}});
    apply(views, {{"kind", "request"}, {"op", "view"}, {"rotation", data.at("rotation")}});
}

void appearance(State& state, const Json& data) {
    const auto& colors = data.at("colors").get_ref<const std::string&>();
    require(colors.size() == 24 || colors.size() == 30, invalid);
    auto& p = state.colors;
    const char* text = colors.data();
    for (auto role : {&p.background, &p.foreground, &p.bright, &p.accent, &p.urgent}) {
        if (text == colors.data() + colors.size()) {
            p.inferUrgent();
            break;
        }
        unsigned rgb = 0;
        const auto result = std::from_chars(text, text + 6, rgb, 16);
        require(result.ec == std::errc{} && result.ptr == text + 6, invalid);
        *role = rgb565(rgb);
        text += 6;
    }
    state.font = Font(number(data.at("font"), unsigned(Font::Count) - 1));
    state.signal = number(data.at("signal"), 4);
    state.link = Link::Online;
    state.host = Host::Desktop;
    const auto clock = number(data.at("clock"), 24);
    require((clock == 0 || clock == 12 || clock == 24) && data.at("hour12").is_boolean(), invalid);
    state.hour12 = clock ? clock == 12 : data.at("hour12").get<bool>();
    if (data.at("clockSet").get<bool>()) {
        const auto sync = clockRequest({{"hour12", state.hour12}});
        state.localMs = (sync.at("epoch").get<int64_t>() + sync.at("offsetMinutes").get<int>() * 60) * 1000;
        sync.at("language").get_ref<const std::string&>().copy(state.date.language, 2);
        state.date.order = sync.at("order").get<uint8_t>();
    }
}

struct MemoryPanel final : Panel {
    using Pixel = std::array<unsigned char, 3>;
    std::array<Pixel, rasterSide * rasterSide> pixels;
    int y = 0;

    static Pixel rgb(uint16_t color) {
        return {uint8_t((color >> 11) * 255 / 31), uint8_t(((color >> 5) & 63) * 255 / 63),
                uint8_t((color & 31) * 255 / 31)};
    }
    void clear(uint16_t color) override { pixels.fill(rgb(color)); }
    void beginBand(int top, int) override { y = top; }
    void row(const uint16_t* line) override {
        require(y >= 0 && y < rasterSide, "preview_failed");
        std::transform(line, line + rasterSide, pixels.begin() + y * rasterSide, rgb);
        ++y;
    }
    void endBand() override {}

    std::string png() const {
        png_image image{};
        image.version = PNG_IMAGE_VERSION;
        image.width = image.height = rasterSide;
        image.format = PNG_FORMAT_RGB;
        png_alloc_size_t size = PNG_IMAGE_PNG_SIZE_MAX(image);
        std::vector<unsigned char> bytes(size);
        require(png_image_write_to_memory(&image, bytes.data(), &size, 0, pixels.data(), 0, nullptr),
                "preview_failed");
        std::unique_ptr<gchar, decltype(&g_free)> encoded(g_base64_encode(bytes.data(), size), g_free);
        return encoded.get();
    }
};
} // namespace

Json preview() try {
    const auto data = snapshot();
    State state;
    appearance(state, data);
    replay(state.views, data, state.localMs);
    MemoryPanel panel;
    Display{}.update(panel, state);
    Json titles = Json::array();
    Views::Title title;
    for (unsigned i = 1; i <= state.views.viewCount(); ++i) {
        require(state.views.title(state.views.workspace, i, title), invalid);
        titles.push_back(title);
    }
    return {{"png", panel.png()}, {"titles", titles}};
} catch (const Json::exception&) {
    throw Error(invalid);
}
} // namespace tv
