#include "usb.hpp"
#include "stock_catalog.hpp"
#include "stock_extract.hpp"
#include "stock_image.hpp"
#include "date.hpp"

#include <ctime>
#include <cstdlib>

namespace tv {
ImagePin verifyApplication(Session& session) {
    ImagePin pin{imageSize(session.source), imageHash(session.source)};
    if (session.source == Firmware::Oma) {
        // All 1.0.0 builds have the same USB greeting. Bound the read
        // to an exact known length, then verify the entire image below.
        std::array<unsigned char, 24> header{};
        if (esp_loader_flash_read(&session.loader, header.data(), 0x1000, header.size()) != ESP_LOADER_SUCCESS)
            throw TransferError("read_failed");
        const auto size = stock::applicationLength(header);
        if (size != pin.size) {
            for (auto earlier : earlierOma)
                if (size == earlier.size) pin = earlier;
            require(size == pin.size, "unknown_firmware");
        }
    }
    std::vector<unsigned char> app(pin.size);
    if (esp_loader_flash_read(&session.loader, app.data(), 0, pin.size) != ESP_LOADER_SUCCESS)
        throw TransferError("read_failed");
    const auto digest = hash(app);
    if (session.source == Firmware::Oma && digest != pin.digest) {
        for (auto earlier : earlierOma)
            if (app.size() == earlier.size && digest == earlier.digest) return earlier;
    }
    require(digest == pin.digest, "unknown_firmware");
    return pin;
}

int brightness(std::string_view level) {
    require(!level.empty() && level.size() <= 3 && level.find_first_not_of("0123456789") == level.npos,
            "invalid_brightness");
    const int percent = std::stoi(std::string(level));
    require(percent >= 5 && percent <= 100, "invalid_brightness");
    return percent;
}

Json clockRequest(const Json& profile) {
    const auto now = std::time(nullptr);
    std::tm local{};
    require(localtime_r(&now, &local) && now >= 946684800 && now < 4102444800LL, "invalid_clock");
    Json result = {{"kind", "request"}, {"op", "sync"}, {"epoch", now},
                   {"offsetMinutes", local.tm_gmtoff / 60}, {"hour12", profile.at("hour12")}};
    result.update(dateStyle());
    try { result["zone"] = timezoneRule(); }
    catch (const Error&) {} // Fixed offsets still work without a POSIX TZif trailer.
    return result;
}

Json syncProfile(std::span<char*> args) {
    require(args.size() == 6 && std::string_view(args[0]) == "--sync", "invalid_profile");
    std::string_view format(args[1]);
    require(format == "12" || format == "24", "invalid_profile");
    Json palette = {{"kind", "request"}, {"op", "palette"}};
    auto setColor = [&](const char* role, std::string_view color) {
        require(color.size() == 7 && color[0] == '#' &&
                    color.find_first_not_of("0123456789abcdefABCDEF", 1) == color.npos,
                "invalid_profile");
        palette[role] = color;
    };
    int i = 2;
    for (auto role : {"background", "foreground", "bright_foreground", "accent"})
        setColor(role, args[i++]);
    if (const char* urgent = std::getenv("OMAVIBETV_URGENT"); urgent && *urgent)
        setColor("urgent", urgent);
    // Only the small, versioned glyph-set index crosses the wire.
    const auto* family = std::getenv("OMAVIBETV_FONT");
    const std::string_view face = family ? family : "";
    palette["font"] = face == "Adwaita Mono" ? 1 : face == "Liberation Mono" ? 2 : 0;
    return {{"palette", palette}, {"hour12", format == "12"}};
}

// Only called after a verified custom image and matching reboot hello. A lost
// acknowledgement must never turn successful flashing into a flash retry.
bool syncAfterBoot(Session& session, const Json& profile) {
    if (profile.is_null())
        return false;
    try {
        auto apply = [&](const Json& request) {
            const auto reply = session.exchange(request);
            const auto target = session.destructive ? Firmware::Oma : session.source;
            require(identifyHello(reply, "applied") == target && !stock::isStock(target),
                    "sync_unconfirmed");
            return reply;
        };
        auto palette = profile.at("palette");
        const bool supportsUrgent = session.destructive || session.source == Firmware::Oma ||
                                    session.source == Firmware::Previous || session.source == Firmware::Durable || session.source == Firmware::Fixed ||
                                    session.source == Firmware::Polish ||
                                    session.source == Firmware::ModesPatch ||
                                    session.source == Firmware::Modes || session.source == Firmware::Facts ||
                                    session.source == Firmware::Flow || session.source == Firmware::Adaptive ||
                                    session.source == Firmware::Tabs || session.source == Firmware::Session ||
                                    session.source == Firmware::Feedback || session.source == Firmware::Urgent;
        const bool current = supportsUrgent || session.source == Firmware::Unified || session.source == Firmware::Follow || session.source == Firmware::Views || session.source == Firmware::Direct || session.source == Firmware::Agents || session.source == Firmware::Remote;
        const bool supportsFont = current || session.source == Firmware::Native;
        if (!supportsUrgent)
            palette.erase("urgent");
        if (!supportsFont)
            palette.erase("font");
        auto ack = apply(palette);
        if (supportsFont && ack["font"] != palette.at("font") &&
            !(current && ack.contains("fontOverride") && ack["fontOverride"].is_number_integer() &&
              ack["fontOverride"] >= 0 && ack["fontOverride"] <= 2 && ack["font"] == ack["fontOverride"]))
            return false;
        // Sample *after* flashing, not when the several-minute job was started.
        auto clock = clockRequest(profile);
        if (!current) {
            clock.erase("language");
            clock.erase("order");
            clock.erase("zone");
        }
        auto reply = apply(clock);
        if (!reply.at("clockSet").get<bool>())
            return false;
        if (!profile.contains("brightness"))
            return true;
        const auto& percent = profile.at("brightness");
        reply = apply({{"kind", "request"}, {"op", "brightness"}, {"percent", percent}});
        return reply.at("clockSet").get<bool>() && reply.at("brightness") == percent;
    } catch (const Error&) {
        return false;
    }
}

Json info(const fs::path& port, const Json& profile, std::string expectedId) {
    const bool targeted = !expectedId.empty();
    for (unsigned rate : {1500000u, 921600u, 460800u, bootRate}) {
        emit({{"event", "connecting"}, {"baud", rate}});
        try {
            Json result;
            withSession(port, rate, false, [&](Session& session) {
                if (expectedId.empty())
                    expectedId = session.id;
                require(expectedId == session.id, "wrong_device");
                const bool oma = !stock::isStock(session.source);
                require(!targeted || oma, "custom_required");
                std::vector<unsigned char> app;
                ImagePin pin{};
                if (oma) pin = verifyApplication(session);
                else app = stock::readApplication(session, false);
                const auto size = oma ? pin.size : app.size();
                emit({{"event", "read"}, {"pass", 1}, {"bytes", size}, {"total", size}});
                const Json boot = session.restart();
                validateBoard(boot, oma ? session.source : Firmware::StockProbe);
                result = {{"device", session.id},
                          {"baud", rate},
                          {"flashBytes", flashSize},
                          {"board", boot.at("board")},
                          {"firmware", boot.at("firmware")}};
                if (!oma) {
                    const stock::Backup backup{session.id, hash(app), session.stockVersion};
                    result["stock"] = true;
                    result["applicationSha256"] = backup.application;
                    result["recoveryKey"] = backup.key();
                } else {
                    result["applicationSha256"] = pin.digest;
                    result["product"] = "omavibetv";
                    result["freeHeap"] = boot.at("freeHeap");
                    if (compatibleProfile(session.source) && session.source != Firmware::SavedWifi && boot.contains("font"))
                        result["font"] = boot.at("font");
                    if (compatibleProfile(session.source))
                        result["wifiSaved"] = boot.value("wifiSaved", false);
                    const bool synced = syncAfterBoot(session, profile);
                    result["synced"] = synced;
                    if (synced)
                        result["brightness"] = profile.value("brightness", boot.at("brightness").get<int>());
                }
            });
            return result;
        } catch (const TransferError& e) {
            if (rate == bootRate)
                throw;
            emit({{"event", "retry"}, {"code", e.what()}, {"baud", rate}});
        }
    }
    throw Error("transfer_failed");
}
} // namespace tv
