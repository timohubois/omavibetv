// Run the firmware's actual rasterizer, clock and serial parser without a TV.
#include "display.h"
#include "usb.h"
#include "http.h"
#include "settings.h"
namespace tv { void corruptProfileForTest(size_t byte); void seedPreviousProfileForTest(const Join&); }

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {
using namespace tv;
struct Screen final : Panel {
    std::array<uint16_t, side * side> pixels{};
    std::vector<int> bands;
    int clears = 0, pos = 0, end = 0;

    void clear(uint16_t color) override {
        ++clears;
        pixels.fill(color);
    }
    void beginBand(int y, int height) override {
        assert(pos == end && y >= 0 && height > 0 && y + height <= side);
        bands.push_back(y);
        pos = side * y;
        end = side * (y + height);
    }
    void row(const uint16_t *data) override {
        assert(pos + side <= end);
        std::copy_n(data, side, pixels.begin() + pos);
        pos += side;
    }
    void endBand() override { assert(pos == end); }
    void save(const char *path) const {
        auto *file = fopen(path, "wb");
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

Usb usb;
State state;
Reply send(const std::string &line) {
    for (char c : line)
        assert(usb.feed(c, state) == Reply::None);
    return usb.feed('\n', state);
}
} // namespace

int main(int argc, char **argv) {
    // Optional integration mode: consume a synthetic token followed by the
    // raw libcurl requests captured on loopback by helper/tests/network.py.
    if (argc == 2 && std::string(argv[1]) == "--http") {
        char token[65]{};
        assert(fread(token, 1, 64, stdin) == 64);
        const auto verifier = digest(token, 64);
        Http http;
        for (int c; (c = getchar()) != EOF;) {
            if (auto status = http.feed(char(c), verifier, state)) {
                printf("%d %u %d %d\n", status, unsigned(state.brightness), state.clockChanged,
                       state.hour12);
                http.reset();
            }
        }
        return 0;
    }
    static_assert(sizeof(Display) <= 512);
    static_assert(rgb565(0xff0000) == 0xf800 && rgb565(0xffffff) == 0xffff);
    Screen panel;
    Display display;
    auto draw = [&]() {
        panel.bands.clear();
        display.update(panel, state);
        // Every partial update must produce the exact same pixels as a fresh draw.
        Screen fresh;
        Display().update(fresh, state);
        assert(panel.pixels == fresh.pixels);
    };
    draw();
    assert(state.localMs < 0 && state.brightness == 20 && panel.clears == 1);
    panel.save("boot.ppm");
    draw();
    assert(panel.bands.empty());

    const std::string hello = R"({"kind":"request","op":"hello"})";
    assert(send(hello + "\r") == Reply::Hello);
    assert(send(hello + hello) == Reply::Invalid);
    assert(send(std::string(256, ' ') + hello) == Reply::Invalid);
    assert(send(hello + '\0') == Reply::Invalid);
    assert(send("{bad json") == Reply::Invalid);
    assert(send(hello) == Reply::Hello);
    assert(send(R"({"kind":"request","op":"brightness","percent":101})") == Reply::Invalid);
    assert(send(R"({"kind":"request","op":"brightness","percent":-1})") == Reply::Invalid);
    assert(send(R"({"kind":"request","op":"brightness","percent":"90"})") == Reply::Invalid);
    assert(state.brightness == 20);
    assert(send(R"({"kind":"request","op":"brightness","percent":0})") == Reply::Applied);
    assert(state.brightness == 0);
    assert(send(R"({"kind":"request","op":"brightness","percent":100})") == Reply::Applied);
    assert(state.brightness == 100);
    draw();
    assert(panel.bands.empty());

    state.tick(UINT32_MAX - 499);
    // 2024-02-28 22:59:59 UTC + 01:00, one second before leap day.
    assert(
        send(
            R"({"kind":"request","op":"sync","epoch":1709161199,"offsetMinutes":60,"hour12":false})") ==
        Reply::Applied);
    assert(state.localMs == 1709164799000LL);
    draw();
    assert(panel.bands == std::vector<int>({88, 152}));
    // Only the colon is accented. Workspace and connection symbols stay monochrome.
    auto pixel = [&](int x, int y) { return panel.pixels[y * side + x]; };
    assert(pixel(120, 110) == state.colors.accent);
    assert(std::find(panel.pixels.begin(), panel.pixels.begin() + 40 * side, state.colors.accent)
           == panel.pixels.begin() + 40 * side);
    panel.save("clock.ppm");
    state.tick(499);
    draw();
    assert(panel.bands.empty());
    state.tick(500);
    draw();
    assert(state.localMs == 1709164800000LL && panel.bands == std::vector<int>({88, 152}));
    panel.save("leap.ppm");
    state.tick(60500);
    draw();
    assert(panel.bands == std::vector<int>({88}) && panel.clears == 1);
    const auto now = state.localMs;
    assert(send(R"({"kind":"request","op":"sync","epoch":0,"offsetMinutes":0,"hour12":true})") ==
           Reply::Invalid);
    assert(
        send(
            R"({"kind":"request","op":"sync","epoch":1709161199,"offsetMinutes":841,"hour12":true})") ==
        Reply::Invalid);
    assert(state.localMs == now && !state.hour12);
    assert(
        send(
            R"({"kind":"request","op":"sync","epoch":1709164800,"offsetMinutes":0,"hour12":true})") ==
        Reply::Applied);
    draw();
    panel.save("midnight.ppm");
    assert(
        send(
            R"({"kind":"request","op":"sync","epoch":1709208000,"offsetMinutes":0,"hour12":true})") ==
        Reply::Applied);
    draw();
    panel.save("noon.ppm");
    assert(
        send(
            R"({"kind":"request","op":"sync","epoch":1709208000,"offsetMinutes":-240,"hour12":true})") ==
        Reply::Applied);
    draw();
    panel.save("morning.ppm");
    const auto original = state.colors;
    assert(send(R"({"kind":"request","op":"palette","background":"#FFFFFF","foreground":"#333333","bright_foreground":"#111111","accent":"#abcdef","urgent":"#xyzxyz"})") == Reply::Invalid);
    assert(state.colors.urgent == original.urgent);
    assert(
        send(
            R"({"kind":"request","op":"palette","background":"#FFFFFF","foreground":"#333333","bright_foreground":"#111111","accent":"#badhex"})") ==
        Reply::Invalid);
    assert(state.colors.background == original.background);
    assert(
        send(
            R"({"kind":"request","op":"palette","background":"#eff1f5","foreground":"#4c4f69","bright_foreground":"#111111","accent":"#1E66F5"})") ==
        Reply::Applied);
    draw();
    assert(panel.clears == 1 && panel.pixels.front() == rgb565(0xeff1f5));
    panel.save("light.ppm");
    state.link = Link::Joining;
    draw();
    assert(panel.bands == std::vector<int>({16, 191}));
    state.link = Link::Online;
    draw();
    state.signal = 4;
    state.contact(Host::Desktop);
    draw();
    assert(panel.bands == std::vector<int>({16}));
    panel.save("wifi.ppm");
    // The native active square is centered on workspace 1, not a number.
    for (int x = 50; x <= 61; ++x)
        assert(panel.pixels[28 * side + x] == state.colors.bright);
    for (int i = 191 * side; i < side * side; ++i)
        assert(panel.pixels[i] == state.colors.background);
    State activity;
    activity.tick(UINT32_MAX - 100);
    activity.contact(Host::Usb);
    activity.tick(2898);
    assert(activity.host == Host::Usb);
    activity.tick(2899);
    assert(activity.host == Host::None);
    activity.contact(Host::Desktop);
    activity.tick(77899);
    assert(activity.host == Host::None);
    const auto face = [](std::string value) {
        return R"({"kind":"request","op":"palette","background":"#eff1f5","foreground":"#4c4f69","bright_foreground":"#111111","accent":"#1E66F5","font":)" + value + "}";
    };
    const auto jetbrains = panel.pixels;
    assert(send(face("1")) == Reply::Applied);
    draw();
    assert(panel.pixels != jetbrains && state.font == Font::Adwaita);
    panel.save("adwaita.ppm");
    assert(send(face("2")) == Reply::Applied);
    draw();
    assert(panel.clears == 1 && panel.pixels != jetbrains && state.font == Font::Liberation);
    panel.save("liberation.ppm");
    for (const char* invalid : {"3", "-1", "1.5", "\"0\"", "null"})
        assert(send(face(invalid)) == Reply::Invalid && state.font == Font::Liberation);
    state.host = Host::None;
    state.link = Link::Retrying;
    draw();

    Join join{};
    auto provision = [&](const std::string &line) {
        for (char c : line)
            assert(usb.feed(c, state, &join) == Reply::None);
        return usb.feed('\n', state, &join);
    };
    const std::string token(64, 'b');
    std::string frame =
        R"({"kind":"request","op":"join","ssid":"74657374","key":"3132333435363738","zone":"CET-1CEST,M3.5.0,M10.5.0/3","device":")" +
        std::string(32, 'a') + R"(","token":")" + token + R"("})";
    assert(provision(frame) == Reply::Join);
    const auto verifier = digest(token.data(), token.size());
    assert(std::string(join.ssid) == "test" && join.verifier == verifier);
    assert(provision(R"({"kind":"request","op":"saveWifi"})") == Reply::Save);
    State cold;
    Join restored{};
    assert(!loadProfile(restored, cold) && !saveProfile(join, state));
    state.link = Link::Online;
    assert(saveProfile(join, state));
    join.clear();
    assert(!*join.key && join.verifier == Digest{});
    assert(loadProfile(restored, cold) && restored.verifier == verifier);
    assert(std::string(restored.ssid) == "test" && std::string(restored.key) == "12345678");
    assert(cold.font == Font::Liberation && cold.brightness == state.brightness && cold.hour12 == state.hour12 &&
           cold.colors.accent == state.colors.accent && cold.localMs == -1);
    for (size_t i = 0; i < 332; ++i) {
        corruptProfileForTest(i);
        assert(!loadProfile(restored, cold));
        corruptProfileForTest(i);
    }
    const auto phone = digest("test", 4);
    assert(saveAccess({}, phone));
    Digest mobile{};
    assert(loadProfile(restored, cold, &mobile) && mobile == phone && restored.verifier == Digest{});
    assert(cold.brightness == state.brightness);
    assert(send(R"({"kind":"request","op":"preferences","follow":false,"colors":"112233aabbccddeeff123456","clock":24,"fontOverride":2})") == Reply::Applied);
    assert(send(R"({"kind":"request","op":"preferences","follow":false,"colors":"112233aabbccddeeff123456fc9756"})") == Reply::Applied);
    assert(send(R"({"kind":"request","op":"palette","background":"#FFFFFF","foreground":"#333333","bright_foreground":"#111111","accent":"#abcdef","urgent":"#5199bb","font":0})") == Reply::Applied);
    assert(state.colors.urgent == rgb565(0xfc9756) && state.desktopColors.urgent == rgb565(0x5199bb));
    assert(send(face("0")) == Reply::Applied && state.font == Font::Liberation && state.colors.background == rgb565(0x112233));
    assert(send(R"({"kind":"request","op":"view","rotation":10})") == Reply::Applied);
    assert(saveProfile(restored,state,mobile) && loadProfile(restored,cold,&mobile));
    assert(cold.views.rotation == 10 && cold.clock == 24 && cold.fontOverride == 2 && !cold.follow);
    assert(send(R"({"kind":"request","op":"preferences","follow":true,"clock":-1})") == Reply::Invalid && !state.follow);
    assert(send(R"({"kind":"request","op":"preferences","follow":true,"fontOverride":-1,"clock":0})") == Reply::Applied);
    assert(state.font == Font::JetBrains && state.colors.background == rgb565(0xeff1f5));
    assert(send(face("2")) == Reply::Applied);
    assert(provision(R"({"kind":"request","op":"forgetWifi"})") == Reply::Forget);
    restored.verifier = verifier;
    seedPreviousProfileForTest(restored);
    assert(loadProfile(restored,cold,&mobile) && restored.verifier == verifier && mobile == Digest{});
    assert(cold.brightness == 50 && cold.follow && cold.clock == 0 && cold.views.rotation == 0);
    assert(saveAccess(verifier, phone));
    assert(loadProfile(restored, cold, &mobile) && mobile == phone && restored.verifier == verifier);
    assert(forgetProfile() && blankProfile() && !loadProfile(restored, cold));
    Screen waiting;
    Display startup;
    startup.update(waiting, cold);
    cold.link = Link::Joining;
    startup.update(waiting, cold);
    Screen fresh;
    Display().update(fresh, cold);
    assert(waiting.pixels == fresh.pixels);
    auto bad = frame;
    bad.replace(bad.find("7465"), 4, "0000");
    assert(provision(bad) == Reply::Invalid && !*join.ssid);
    assert(provision(std::string(512, 'X') + frame) == Reply::Invalid);
    assert(provision(hello) == Reply::Hello);
    const std::string endpoint = "POST /api/v1/control HTTP/1.1\r\n";
    const std::string headers =
        "Content-Type: application/json\r\nAuthorization: Bearer " + token + "\r\n";
    const std::string level = R"({"kind":"request","op":"brightness","percent":31})";
    auto post = [&](std::string h, std::string body) {
        return endpoint + h + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    };
    Http http;
    auto receive = [&](const std::string &data) {
        http.reset();
        for (char c : data)
            if (auto status = http.feed(c, verifier, state))
                return status;
        return 0;
    };
    assert(receive("GET /api/v1/info HTTP/1.1\r\n\r\n") == 204);
    assert(receive(post("", level)) == 401);
    assert(receive(post("Authorization: Bearer " + std::string(64, 'a') + "\r\n", level)) == 401);
    assert(receive(post(headers + "Origin: https://example.com\r\n", level)) == 400);
    assert(receive(post(headers + "Content-Length: 1\r\n", level)) == 400);
    assert(receive(post(headers + "Transfer-Encoding: chunked\r\n", level)) == 400);
    assert(receive(post(headers, frame)) == 413 || receive(post(headers, frame)) == 400);
    assert(receive(post(headers, R"({"kind":"request","op":"disconnect"})")) == 400);
    assert(receive(post(headers, R"({"kind":"request","op":"saveWifi"})")) == 400);
    assert(receive(post(headers, R"({"kind":"request","op":"forgetWifi"})")) == 400);
    assert(receive(post(headers, std::string(256, 'a'))) == 413);
    assert(receive(post(headers, level + hello)) == 400);
    assert(receive(post(headers, level).substr(0, 100)) == 0);
    assert(state.brightness == 100);
    assert(receive(post(headers, face("3"))) == 400 && state.font == Font::Liberation);
    assert(receive(post(headers, face("0"))) == 200 && state.font == Font::JetBrains);
    assert(receive(post(headers, level)) == 200 && state.brightness == 31);
    puts("PASS: renderer, USB, clock, Wi-Fi save, reload, corruption, forget, bounded HTTP and authenticated controls");
}
