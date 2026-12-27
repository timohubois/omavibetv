#include "stock_catalog.hpp"
#include <glib.h>

namespace tv {
std::string hash(View data) {
    auto* hex = g_compute_checksum_for_data(G_CHECKSUM_SHA256, data.data(), data.size());
    require(hex != nullptr, "hash_failed");
    std::string result(hex);
    g_free(hex);
    return result;
}

void validateId(std::string_view id) {
    require(id.size() == idLength && id.find_first_not_of("0123456789abcdef") == id.npos,
            "invalid_device_id");
}

size_t imageSize(Firmware firmware) {
    require(firmware != Firmware::StockProbe, "unknown_firmware");
    if (stock::isStock(firmware)) return stock::original(firmware).size;
    if (firmware == Firmware::Previous) return previousSize;
    if (firmware == Firmware::Legacy) return legacySize;
    if (firmware == Firmware::Durable) return durableSize;
    if (firmware == Firmware::Fixed) return fixedSize;
    if (firmware == Firmware::Polish) return polishSize;
    if (firmware == Firmware::ModesPatch) return modesPatchSize;
    if (firmware == Firmware::Modes) return modesSize;
    if (firmware == Firmware::Facts) return factsSize;
    if (firmware == Firmware::Flow) return flowSize;
    if (firmware == Firmware::Adaptive) return adaptiveSize;
    if (firmware == Firmware::Tabs) return tabsSize;
    if (firmware == Firmware::Session) return sessionSize;
    if (firmware == Firmware::Feedback) return feedbackSize;
    if (firmware == Firmware::Urgent) return urgentSize;
    if (firmware == Firmware::Unified) return unifiedSize;
    if (firmware == Firmware::Follow) return followSize;
    if (firmware == Firmware::Views) return viewsSize;
    if (firmware == Firmware::Direct) return directSize;
    if (firmware == Firmware::Agents) return agentsSize;
    if (firmware == Firmware::Remote) return remoteSize;
    if (firmware == Firmware::Native) return nativeSize;
    if (firmware == Firmware::SavedWifi) return savedSize;
    return firmware == Firmware::VolatileWifi ? volatileSize : omaSize;
}
std::string_view imageHash(Firmware firmware) {
    require(firmware != Firmware::StockProbe, "unknown_firmware");
    if (stock::isStock(firmware)) return stock::original(firmware).application;
    if (firmware == Firmware::Previous) return previousSha256;
    if (firmware == Firmware::Legacy) return legacySha256;
    if (firmware == Firmware::Durable) return durableSha256;
    if (firmware == Firmware::Fixed) return fixedSha256;
    if (firmware == Firmware::Polish) return polishSha256;
    if (firmware == Firmware::ModesPatch) return modesPatchSha256;
    if (firmware == Firmware::Modes) return modesSha256;
    if (firmware == Firmware::Facts) return factsSha256;
    if (firmware == Firmware::Flow) return flowSha256;
    if (firmware == Firmware::Adaptive) return adaptiveSha256;
    if (firmware == Firmware::Tabs) return tabsSha256;
    if (firmware == Firmware::Session) return sessionSha256;
    if (firmware == Firmware::Feedback) return feedbackSha256;
    if (firmware == Firmware::Urgent) return urgentSha256;
    if (firmware == Firmware::Unified) return unifiedSha256;
    if (firmware == Firmware::Follow) return followSha256;
    if (firmware == Firmware::Views) return viewsSha256;
    if (firmware == Firmware::Direct) return directSha256;
    if (firmware == Firmware::Agents) return agentsSha256;
    if (firmware == Firmware::Remote) return remoteSha256;
    if (firmware == Firmware::Native) return nativeSha256;
    if (firmware == Firmware::SavedWifi) return savedSha256;
    return firmware == Firmware::VolatileWifi ? volatileSha256 : omaSha256;
}

void checkApp(View image, Firmware firmware) {
    const auto size = imageSize(firmware);
    require(image.size() >= size && hash(image.first(size)) == imageHash(firmware),
            "unknown_firmware");
}

Firmware identifyHello(const Json& msg, std::string_view kind) {
    try {
        require(msg.at("kind") == kind && msg.at("board") == "esp8266-smalltv-st7789",
                "unsupported_board");
        const auto& version = msg.at("firmware");
        if (msg.value("product", "") != "omavibetv") {
            const auto& display = msg.at("capabilities").at("display");
            require(version.is_string() && stock::validVersion(version.get_ref<const std::string&>()) &&
                        display.at("widthPx") == 240 && display.at("heightPx") == 240,
                    "unsupported_board");
            return Firmware::StockProbe;
        }
        if (version == omaVersion || version == previousVersion || version == durableVersion || version == fixedVersion || version == polishVersion || version == modesPatchVersion || version == modesVersion || version == factsVersion || version == flowVersion || version == adaptiveVersion || version == tabsVersion || version == sessionVersion || version == feedbackVersion || version == urgentVersion || version == unifiedVersion || version == followVersion || version == viewsVersion || version == directVersion || version == agentsVersion || version == remoteVersion || version == nativeVersion || version == savedVersion || version == volatileVersion || version == legacyVersion) {
            require(msg.at("product") == "omavibetv" &&
                        msg.at("protocolVersion").is_number_integer() &&
                        msg.at("protocolVersion") == 1 && msg.at("clockSet").is_boolean() &&
                        msg.at("brightness").is_number_integer() && msg.at("brightness") >= 0 &&
                        msg.at("brightness") <= 100 && msg.at("freeHeap").is_number_integer() &&
                        msg.at("freeHeap") >= 0 && msg.at("freeHeap") <= 98304,
                    "unsupported_board");
            if (version == previousVersion) return Firmware::Previous;
            if (version == durableVersion) return Firmware::Durable;
            if (version == fixedVersion) return Firmware::Fixed;
            if (version == polishVersion) return Firmware::Polish;
            if (version == modesPatchVersion) return Firmware::ModesPatch;
            if (version == modesVersion) return Firmware::Modes;
            if (version == factsVersion) return Firmware::Facts;
            if (version == flowVersion) return Firmware::Flow;
            if (version == adaptiveVersion) return Firmware::Adaptive;
            if (version == tabsVersion) return Firmware::Tabs;
            if (version == sessionVersion) return Firmware::Session;
            if (version == feedbackVersion) return Firmware::Feedback;
            if (version == urgentVersion) return Firmware::Urgent;
            if (version == unifiedVersion) return Firmware::Unified;
            if (version == followVersion) return Firmware::Follow;
            if (version == viewsVersion) return Firmware::Views;
            if (version == directVersion) return Firmware::Direct;
            if (version == agentsVersion) return Firmware::Agents;
            if (version == remoteVersion) return Firmware::Remote;
            if (version == nativeVersion) return Firmware::Native;
            if (version == savedVersion) return Firmware::SavedWifi;
            if (version == legacyVersion) return Firmware::Legacy;
            return version == volatileVersion ? Firmware::VolatileWifi : Firmware::Oma;
        }
        throw Error("unsupported_board");
    } catch (const Json::exception&) {
        throw Error("unsupported_board");
    }
}

void validateBoard(const Json& msg, Firmware expected) {
    const auto reported = identifyHello(msg);
    if (expected != Firmware::StockProbe && stock::isStock(expected)) {
        require(reported == Firmware::StockProbe && msg.at("firmware") == stock::original(expected).version,
                "unexpected_firmware");
    } else {
        require(reported == expected, "unexpected_firmware");
    }
}

// esp_loader_read_mac excludes ESP8266. Use the factory OTP mapping from
// Espressif esptool v5.7.0 (targets/esp8266.py, read_mac), not the USB adapter.
std::string deviceId(uint32_t mac0, uint32_t mac1, uint32_t mac3) {
    uint32_t oui = mac3 & 0xffffff;
    if (mac3 == 0) {
        auto vendor = (mac1 >> 16) & 255;
        require(vendor <= 1, "unknown_oui");
        oui = vendor == 0 ? 0x18fe34 : 0xacd074;
    }
    require(oui && !(oui & 0x010000) && ((mac1 & 0xffff) || (mac0 >> 24)), "invalid_mac");
    const unsigned char mac[] = {
        static_cast<unsigned char>(oui >> 16), static_cast<unsigned char>(oui >> 8),
        static_cast<unsigned char>(oui),       static_cast<unsigned char>(mac1 >> 8),
        static_cast<unsigned char>(mac1),      static_cast<unsigned char>(mac0 >> 24)};
    return hash(mac).substr(0, idLength);
}
} // namespace tv
