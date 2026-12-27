#include <Arduino.h>
#include <TFT_eSPI.h>

#include "display.h"
#include "usb.h"
#include "network.h"
#include "settings.h"

namespace {
constexpr uint8_t backlight = 5; // active low, owned here rather than by TFT_eSPI
constexpr int pwmRange = 1023;
static_assert(TFT_WIDTH == tv::side && TFT_HEIGHT == tv::side);
static_assert(sizeof(time_t) >= 8, "The clock requires 64-bit time_t");

class SmallTV final : public tv::Panel {
    TFT_eSPI tft;
    int current = -1;

  public:
    void begin() {
        digitalWrite(backlight, HIGH);
        pinMode(backlight, OUTPUT);
        analogWriteRange(pwmRange);
        tft.init();
        tft.setRotation(0);
        tft.setSwapBytes(true);
    }
    void brightness(uint8_t percent) {
        if (percent == current)
            return;
        current = percent;
        analogWrite(backlight, pwmRange - (pwmRange * percent) / 100);
    }
    void clear(uint16_t color) override { tft.fillScreen(color); }
    void beginBand(int y, int height) override {
        tft.startWrite();
        tft.setAddrWindow(0, y, tv::side, height);
    }
    void row(const uint16_t *pixels) override { tft.pushPixels(pixels, tv::side); }
    void endBand() override { tft.endWrite(); }
};

SmallTV panel;
tv::Display display;
tv::State state;
tv::Usb usb;
tv::Join join;

void refresh() {
    display.update(panel, state);
    panel.brightness(state.views.screenOn() ? state.brightness : 0);
}

void respond(tv::Reply reply) {
    if (reply == tv::Reply::Invalid) {
        Serial.println(F("{\"kind\":\"error\",\"code\":\"invalid_request\"}"));
        return;
    }
    if (reply == tv::Reply::Invite && !tv::invitePhone(state)) {
        Serial.println(F("{\"kind\":\"error\",\"code\":\"wifi_unavailable\"}"));
        return;
    }
    if (reply == tv::Reply::Join)
        tv::joinNetwork(join, state);
    if (reply == tv::Reply::Disconnect || reply == tv::Reply::Forget)
        tv::disconnectNetwork(state);
    if ((reply == tv::Reply::Save && !tv::rememberNetwork(state)) ||
        (reply == tv::Reply::Forget && !tv::forgetProfile())) {
        Serial.println(F("{\"kind\":\"error\",\"code\":\"wifi_storage_failed\"}"));
        return;
    }
    if (reply != tv::Reply::Hello) {
        state.contact(tv::Host::Usb);
        refresh();
    }
    // Deliberately distinct from a stock VibeTV hello. The stock-only
    // maintenance helper must not authorize writes based on this response.
    Serial.printf_P(PSTR("{\"kind\":\"%s\",\"product\":\"omavibetv\",\"protocolVersion\":1,"
                         "\"board\":\"esp8266-smalltv-st7789\",\"firmware\":\"1.0.0\","
                         "\"clockSet\":%s,\"brightness\":%u,\"freeHeap\":%u,\"ip\":\"%s\","
                         "\"font\":%u,\"fontOverride\":%d,\"wifiSaved\":%s}\n"),
                    reply == tv::Reply::Hello ? "hello" : "applied",
                    state.localMs >= 0 ? "true" : "false", unsigned(state.brightness),
                    unsigned(ESP.getFreeHeap()), tv::address(), unsigned(state.font), int(state.fontOverride), tv::remembered() ? "true" : "false");
    if (reply == tv::Reply::Forget) {
        Serial.flush();
        delay(100);
        ESP.restart();
    }
}
} // namespace

void setup() {
    Serial.begin(115200);
    panel.begin();
    tv::startNetwork(join, state);
    refresh();
}

void loop() {
    state.tick(millis());
    for (unsigned i = 0; i < 128 && Serial.available(); ++i) {
        const auto reply = usb.feed(char(Serial.read()), state, &join);
        if (reply != tv::Reply::None)
            respond(reply);
    }
    tv::pollNetwork(state, refresh);
    refresh();
    delay(5);
}
