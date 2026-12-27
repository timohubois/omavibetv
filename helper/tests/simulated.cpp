// Fake the serial session and only the five Espressif calls made by the
// production writer. No Linux port, USB device or hardware library is linked.
#include "stock.hpp"
#include "stock_extract.hpp"
#include "stock_image.hpp"
#include "stock_image_fixture.hpp"
#include <cstdio>

#include <algorithm>
#include <cstring>

namespace {
using namespace tv;
std::string scenario;
std::vector<unsigned char> flash(flashSize, 0xa5);
size_t written, verified;
bool active, boot, erased;
unsigned rfReads, profileChecks;
constexpr size_t otaTarget = 0x100000, otaSource = 0x200000, sector = stock::sector;
size_t otaTargetExtent, otaSourceExtent;
unsigned otaTargetReads, otaSourceReads, otaLiveReads;

void arrangeOta() {
    const auto test = std::string_view(scenario).substr(4);
    // These synthetic pins differ in length and first app header. The second
    // pin spans an extra sector; fill unowned flash with a non-erased pattern.
    const auto targetSize = test == "current-target" ? omaSize :
                            test == "longer" ? earlierOma[1].size : earlierOma[0].size;
    const auto sourceSize = test == "same-image" ? targetSize : test == "current-source" ? omaSize :
                            test == "longer" ? earlierOma[0].size : earlierOma[1].size;
    auto image = [](size_t size) {
        std::vector<unsigned char> app((size + sector - 1) / sector * sector, 0xff);
        for (size_t i = 0; i < sector; ++i) app[i] = static_cast<unsigned char>(i);
        std::fill(app.begin() + sector, app.begin() + size, 'X');
        unsigned offset = sector;
        for (auto v : {0x400205e9u, 0x401000c0u, 0x40201010u, 590000u, unsigned(size), 0u}) {
            stock::fixture::word(app, offset, v);
            offset += 4;
        }
        return app;
    };
    const auto target = image(targetSize), old = image(sourceSize);
    otaTargetExtent = target.size();
    otaSourceExtent = old.size();
    auto live = Bytes(flash);
    std::ranges::copy(target, live.begin() + otaTarget + (test == "wrong-offset" ? sector : 0));
    std::ranges::copy(old, live.begin() + otaSource);
    std::ranges::copy(old, live.begin());

    if (test == "stock" || test == "stock-same-size") {
        const auto stockApp = stock::fixture::application("1.0.58", test == "stock" ? 492736 : sourceSize);
        std::ranges::copy(stockApp, live.begin());
        return;
    }
    if (test == "old-intact") return;
    if (test == "target-intact") {
        std::ranges::copy(target, live.begin());
        return;
    }
    if (test == "first-crc") live[sector + 20] |= 0x80;
    else if (test == "first-length") live[sector + 16] |= 0x40;
    else if (test == "first-partial-erase") live[sector + 24] |= 0x80;
    else if (test == "first-partial-write") {
        std::ranges::fill(live.subspan(sector, sector), 0xff);
        std::ranges::copy(View(target).subspan(sector, 768), live.begin() + sector);
    } else if (test == "first-impossible") live[sector + 24] = 0;
    else if (test == "out-of-order")
        std::ranges::copy(View(target).last(sector), live.begin() + target.size() - sector);
    else if (test == "mid-torn" || test == "two-torn" || test == "shorter" || test == "longer") {
        std::ranges::copy(View(target).subspan(sector, sector), live.begin() + sector);
        if (test != "longer") std::ranges::fill(live.subspan(2 * sector, sector), 0xff);
        if (test == "two-torn") std::ranges::fill(live.subspan(3 * sector, sector), 0xff);
    } else std::ranges::fill(live.subspan(sector, sector), 0xff);

    if (test == "shorter") live[target.size()] = 0;
    if (test == "longer") live[old.size()] = 0;
    if (test == "bad-source") live[otaSource + 2 * sector] ^= 1;
    if (test == "bad-target") live[otaTarget + 2 * sector] ^= 1;
    if (test == "bad-source-padding") live[otaSource + sourceSize] = 0;
    if (test == "bad-target-padding") live[otaTarget + targetSize] = 0;
    if (test == "partial-boot") live[0] = 0xff;
}

Json omaHello() {
    return {{"kind", "hello"},        {"board", stock::board}, {"firmware", !erased && scenario.starts_with("oma-legacy") ? legacyVersion :
                                                   !erased && scenario == "oma-volatile" ? volatileVersion :
                                                   !erased && scenario.starts_with("oma-saved") ? savedVersion :
                                                   !erased && scenario == "oma-native" ? nativeVersion :
                                                   !erased && scenario == "oma-remote" ? remoteVersion :
                                                   !erased && scenario == "oma-agents" ? agentsVersion :
                                                   !erased && scenario == "oma-direct" ? directVersion :
                                                   !erased && scenario == "oma-views" ? viewsVersion :
                                                   !erased && scenario == "oma-follow" ? followVersion :
                                                   !erased && scenario == "oma-unified" ? unifiedVersion :
                                                   !erased && scenario == "oma-urgent" ? urgentVersion :
                                                   !erased && scenario == "oma-feedback" ? feedbackVersion :
                                                   !erased && scenario == "oma-session" ? sessionVersion :
                                                   !erased && scenario == "oma-tabs" ? tabsVersion :
                                                   !erased && scenario == "oma-adaptive" ? adaptiveVersion :
                                                   !erased && scenario == "oma-flow" ? flowVersion :
                                                   !erased && scenario.starts_with("oma-facts") ? factsVersion :
                                                   !erased && scenario.starts_with("oma-modes") ? modesVersion :
                                                   !erased && scenario.starts_with("oma-patch") ? modesPatchVersion :
                                                   !erased && scenario.starts_with("oma-polish") ? polishVersion :
                                                   !erased && scenario.starts_with("oma-fixed") ? fixedVersion :
                                                   !erased && scenario.starts_with("oma-durable") ? durableVersion :
                                                   !erased && scenario.starts_with("oma-previous") ? previousVersion : omaVersion},
            {"product", "omavibetv"}, {"protocolVersion", 1},  {"clockSet", false},
            {"brightness", 20},       {"freeHeap", 39888},
            {"wifiSaved", scenario == "oma-online"}, {"ip",scenario == "oma-online" ? "127.0.0.1" : ""}};
}

std::string stockVersion = "1.0.50";
size_t stockSize = appSize;

Json hello() {
    Json result = {{"kind", "hello"},
                   {"board", "esp8266-smalltv-st7789"},
                   {"firmware", stockVersion},
                   {"capabilities", {{"display", {{"widthPx", 240}, {"heightPx", 240}}}}}};
    if (scenario == "other-label") result["firmware"] = "1.0.99";
    if (scenario == "unsafe-label") result["firmware"] = "../1.0.50";
    if (scenario == "other")
        result["board"] = "other";
    if (scenario == "malformed")
        result.erase("capabilities");
    return result;
}

void bounds(size_t offset, size_t length) {
    require(length && length <= 65536 && offset % 4096 == 0 && length % 4096 == 0 &&
                offset + length <= flash.size(),
            "bad_flash_range");
    require(offset + length <= 0x3fc000 || offset >= 0x3fd000, "touched_rf");
}
} // namespace

namespace tv {
std::array<unsigned char, 16> stock::assetChecksum(esp_loader_t&, uint32_t offset, uint32_t size) {
    // Refuse to read an unrecognized filesystem, even with a valid synthetic app.
    require(scenario == "missing-theme" && offset == 0x34e000 && size == 656, "bad_asset_check");
    return {};
}

stock::ProfileChecksum checksumSector(esp_loader_t&, uint32_t offset) {
    require(offset == stock::profileStart && (scenario.starts_with("oma-saved") || scenario == "oma-native" || scenario == "oma-remote" || scenario == "oma-agents" || scenario == "oma-direct" || scenario == "oma-views" || scenario == "oma-follow" || scenario == "oma-unified" || scenario == "oma-urgent" || scenario == "oma-feedback" || scenario == "oma-session" || scenario == "oma-tabs" || scenario == "oma-adaptive" || scenario == "oma-flow" || scenario == "oma-facts" || scenario == "oma-modes" || scenario == "oma-patch" || scenario == "oma-polish" || scenario == "oma-fixed" || scenario == "oma-durable" || scenario == "oma-previous" || scenario == "oma-first" || scenario == "oma-second" || scenario == "oma-third" || scenario == "oma-fourth" || scenario == "oma-fifth" || scenario == "oma-sixth" || scenario == "oma"), "wrong_profile");
    ++profileChecks;
    if (erased) {
        require(verified % flashSize == offset, "bad_profile_order");
        verified += stock::sector;
    }
    stock::ProfileChecksum result{};
    result[0] = flash.at(offset);
    if ((scenario == "oma-saved-unstable" && profileChecks == 2) ||
        (scenario == "oma-saved-changed" && profileChecks == 3) ||
        (scenario == "oma-saved-final" && profileChecks == 4))
        result[0] ^= 1;
    return result;
}

Json detect() {
    return Json::array({"stock"});
}

void checkCancellation() {
    require(scenario != "cancel", "cancelled");
}

void withSession(const fs::path& port, unsigned rate, bool resume,
                 const std::function<void(Session&)>& action) {
    scenario = port.string();
    const bool oma = scenario.starts_with("oma");
    if (scenario == "stock58") { stockVersion = "1.0.58"; stockSize = 492736; }
    if (scenario == "older") { stockVersion = "0.8.3"; stockSize = 400000; }
    if (scenario == "intermediate") { stockVersion = "1.0.54"; stockSize = 488000; }
    if (scenario == "newer") { stockVersion = "1.2.0"; stockSize = 503040; }
    if (scenario == "collision") { stockVersion = "1.0.0"; stockSize = 482240; }
    if (scenario == "different-build") stockSize += 16;
    auto source = scenario.starts_with("oma-legacy") ? Firmware::Legacy :
                        scenario == "oma-volatile" ? Firmware::VolatileWifi :
                        scenario.starts_with("oma-saved") ? Firmware::SavedWifi :
                        scenario == "oma-native" ? Firmware::Native :
                        scenario == "oma-remote" ? Firmware::Remote :
                        scenario == "oma-direct" ? Firmware::Direct :
                        scenario == "oma-views" ? Firmware::Views :
                        scenario == "oma-follow" ? Firmware::Follow :
                        scenario == "oma-unified" ? Firmware::Unified :
                        scenario == "oma-urgent" ? Firmware::Urgent :
                        scenario == "oma-feedback" ? Firmware::Feedback :
                        scenario == "oma-session" ? Firmware::Session :
                        scenario == "oma-tabs" ? Firmware::Tabs :
                        scenario == "oma-adaptive" ? Firmware::Adaptive :
                        scenario == "oma-flow" ? Firmware::Flow :
                        scenario.starts_with("oma-facts") ? Firmware::Facts :
                        scenario.starts_with("oma-modes") ? Firmware::Modes :
                        scenario.starts_with("oma-patch") ? Firmware::ModesPatch :
                        scenario.starts_with("oma-polish") ? Firmware::Polish :
                        scenario.starts_with("oma-fixed") ? Firmware::Fixed :
                        scenario.starts_with("oma-durable") ? Firmware::Durable :
                        scenario.starts_with("oma-previous") ? Firmware::Previous :
                        scenario == "oma-agents" ? Firmware::Agents :
                        oma ? Firmware::Oma : Firmware::StockProbe;
    const auto marker = source == Firmware::Previous ? 'J' : source == Firmware::Durable ? 'D' : source == Firmware::Fixed ? 'Z' : source == Firmware::Polish ? 'G' :
                        source == Firmware::ModesPatch ? 'P' :
                        source == Firmware::Modes ? 'M' : source == Firmware::Facts ? 'K' :
                        source == Firmware::Flow ? 'L' : source == Firmware::Adaptive ? 'A' :
                        source == Firmware::Tabs ? 'T' : source == Firmware::Session ? 'S' :
                        source == Firmware::Feedback ? 'B' : source == Firmware::Urgent ? 'R' :
                        source == Firmware::Unified ? 'U' :
                        source == Firmware::Follow ? 'F' : 'X';
    if (!resume || oma || scenario == "stock" || scenario == "stock58" ||
        scenario == "different-build" || scenario == "partial-boot" || scenario == "replaced-app") {
        require(scenario != "blank", "no_matching_hello");
        auto first = oma ? omaHello() : hello();
        if (scenario == "oma-wrong-version")
            first["protocolVersion"] = 2;
        if (scenario == "oma-wrong-product")
            first["product"] = "other";
        require(identifyHello(first) == source, "bad_source");
        if (!oma) {
            const auto app = stock::fixture::application(stockVersion, stockSize);
            std::ranges::copy(app, flash.begin());
            if (scenario == "unknown-stock")
                std::fill_n(flash.begin() + 0x1010, 4, 0xff);
        } else {
            for (size_t i = 0; i < appSize; ++i)
                flash[i] = static_cast<unsigned char>(i);
        }
        if (oma && scenario != "oma-spoof") {
            const auto size = scenario == "oma-first" ? earlierOma[0].size :
                              scenario == "oma-second" ? earlierOma[1].size :
                              scenario == "oma-third" ? earlierOma[2].size :
                              scenario == "oma-fourth" ? earlierOma[3].size :
                              scenario == "oma-fifth" ? earlierOma[4].size :
                              scenario == "oma-sixth" ? earlierOma[5].size : imageSize(source);
            std::fill(flash.begin() + 4096, flash.begin() + size, marker);
            if (source == Firmware::Oma) {
                unsigned i = 4096;
                for (auto v : {0x400205e9u, 0x401000c0u, 0x40201010u, 590000u, unsigned(size), 0u}) {
                    stock::fixture::word(flash, i, v);
                    i += 4;
                }
            }
        }
        if (scenario == "partial-boot") std::fill_n(flash.begin() + 1024, 3072, 0xff);
        if (scenario == "replaced-app") {
            flash[0x2020] ^= 1;
            stock::fixture::seal(Bytes(flash).first(stockSize));
        }
        if (scenario == "bad-app" || scenario == "oma-bad-app" || scenario == "oma-legacy-bad" || scenario == "oma-facts-bad" || scenario == "oma-modes-bad" || scenario == "oma-patch-bad" || scenario == "oma-polish-bad" || scenario == "oma-fixed-bad" || scenario == "oma-durable-bad" || scenario == "oma-previous-bad")
            flash.front() ^= 1;
    } else if (scenario.starts_with("ota-")) {
        arrangeOta();
    } else {
        std::fill_n(flash.begin(), 4096, 0xff);
    }
    if (scenario == "fallback" && rate > bootRate)
        throw TransferError("read_failed");
    unsigned calls = 0;
    auto id = verifiedDeviceId([&](uint32_t address) -> uint32_t {
        ++calls;
        if (address == 0x3ff00050) return scenario == "unstable-otp" && calls == 4 ? 0x56000001 : 0x56000000;
        return address == 0x3ff00054 ? 0x1234 : 0;
    });
    require(calls == 6, "otp_not_repeated");
    if (scenario == "swap")
        id[0] = id[0] == '0' ? '1' : '0';
    if (scenario == "bad-otp")
        id = deviceId(0, 0, 0);

    esp_loader_t loader{};
    bool restarted = false;
    unsigned requests = 0;
    Session session{
        loader, id,
        [&]() {
            require(!restarted, "double_reset");
            restarted = true;
            if (!erased)
                return oma ? omaHello() : hello();
            require(boot && !active && verified == 2 * flashSize && rfReads == 2, "early_reboot");
            require(scenario != "reset", "reset_unconfirmed");
            const bool custom = hash(View(flash).first(omaSize)) == omaSha256;
            size_t end = omaSize;
            if (custom) checkApp(flash, Firmware::Oma);
            else if (flash[4096] == 0) { // Original pinned legacy fixture.
                checkApp(flash, Firmware::Stock);
                end = appSize;
                stockVersion = "1.0.50";
            } else {
                end = stock::applicationLength(View(flash).subspan(4096, 24));
                const auto pos = end - stock::fixture::tail - stock::fixture::rodataSize + stock::board.size() + 2;
                stockVersion = std::string(reinterpret_cast<const char*>(flash.data() + pos), 33);
                stockVersion.resize(stockVersion.find(char(0)));
                stock::validateApplication(View(flash).first(end), stockVersion);
            }
            if (!custom)
                require(hash(View(flash).subspan(0x200000, 0x1fa000)) == stock::pins.filesystem,
                        "bad_fs");
            for (size_t i = end; i < flash.size(); ++i) {
                if (!custom && i >= 0x200000 && i < 0x3fa000)
                    continue;
                const auto start = custom && compatibleProfile(source) ? stock::profileStart : stock::rfStart;
                const auto expected = i >= start && i < stock::sdkStart ? 0xa5 : 0xff;
                require(flash[i] == expected, "stale_data");
            }
            return custom != (scenario == "wrong-boot") ? omaHello() : hello();
        },
        source,
        [&](const Json& request) {
            require(restarted && flash[4096 + 24] == (erased ? 'X' : marker), "sync_before_verified_boot");
            ++requests;
            if (requests == 1 && request.at("op") == "invite") {
                auto reply = omaHello();
                reply["kind"] = "applied";
                return reply;
            }
            if (requests == 1 && request.at("op") == "forgetWifi") {
                auto reply = omaHello();
                reply["kind"] = "applied";
                reply["wifiSaved"] = false;
                return reply;
            }
            if (requests > 3) {
                auto reply = omaHello();
                reply["kind"] = "applied";
                reply["clockSet"] = true;
                if (requests == 4) {
                    require(request.at("op") == "join" && request.at("device") == id &&
                            request.at("ssid") == "746573742d6e6574776f726b" &&
                            request.at("key") == "73796e7468657469632d746573742d6b6579" &&
                            request.at("token").get<std::string>().size() == 64 &&
                            request.dump().size() <= 511, "bad_provisioning");
                } else {
                    require((requests == 5 && request.at("op") == "status") ||
                                (requests == 6 && request.at("op") == "saveWifi"), "bad_status");
                    reply["wifiSaved"] = requests == 6 && scenario != "oma-save-failed";
                    reply["ip"] = "127.0.0.1";
                }
                return reply;
            }
            require(requests <= 3 && request.at("op") == (requests == 1 ? "palette" :
                                                         requests == 2 ? "sync" : "brightness"), "sync_order");
            emit({{"event", "sent"}, {"request", request}});
            if (scenario == "lost-ack")
                throw Error("timeout");
            auto reply = omaHello();
            reply["kind"] = "applied";
            reply["clockSet"] = requests >= 2 && scenario != "oma-clock-unset";
            if (requests == 1 && (erased || source == Firmware::Oma || source == Firmware::Native || source == Firmware::Remote || source == Firmware::Agents || source == Firmware::Direct || source == Firmware::Views || source == Firmware::Follow || source == Firmware::Unified || source == Firmware::Urgent || source == Firmware::Feedback || source == Firmware::Session || source == Firmware::Tabs || source == Firmware::Adaptive || source == Firmware::Flow || source == Firmware::Facts || source == Firmware::Modes || source == Firmware::ModesPatch || source == Firmware::Polish || source == Firmware::Fixed || source == Firmware::Durable || source == Firmware::Previous))
                reply["font"] = scenario == "oma-bad-font" ? Json(255) : request.at("font");
            if (requests == 3 && scenario != "oma-wrong-level")
                reply["brightness"] = request.at("percent");
            if (scenario == "oma-bad-ack")
                reply["product"] = "other";
            return reply;
        }};
    if (!oma && !resume) session.stockVersion = hello().at("firmware");
    action(session);
    require(!session.destructive || (boot && rate == 460800), "incomplete_restore");
}
} // namespace tv

extern "C" esp_loader_error_t esp_loader_flash_read(esp_loader_t*, uint8_t* out, uint32_t offset,
                                                    uint32_t size) {
    require(!active && size_t(offset) + size <= flash.size(), "bad_read");
    if (scenario == "fail")
        return ESP_LOADER_ERROR_TIMEOUT;
    if (scenario == "missing-theme")
        require((offset == 0 && size == appSize) || (offset == 4096 && size == 24), "unexpected_asset_read");
    if (scenario == "during-preflight" && offset == stock::rfStart && rfReads == 1) {
        emit({{"event", "preflight"}});
        require(std::getchar() == 'y', "test_cancelled");
    }
    std::copy_n(flash.data() + offset, size, out);
    if (!erased && offset >= otaSource && offset < stock::rfStart) {
        require(scenario.starts_with("ota-") && scenario != "ota-bad-target" &&
                    scenario != "ota-bad-target-padding" && scenario != "ota-target-unstable" &&
                    scenario != "ota-wrong-offset" && scenario != "ota-partial-boot" &&
                    scenario != "ota-stock" && scenario != "ota-old-intact" && scenario != "ota-target-intact" &&
                    otaTargetReads == 2,
                "unexpected_ota_source_read");
        require((offset == otaSource + sector && size == 24) ||
                    (offset == otaSource && size == otaSourceExtent), "bad_ota_source_range");
        if (offset == otaSource && ++otaSourceReads == 2 && scenario == "ota-source-unstable") out[0] ^= 1;
    } else if (!erased && offset >= otaTarget && offset < otaSource) {
        require((offset == otaTarget + sector && size == 24) ||
                    (scenario.starts_with("ota-") && offset == otaTarget && size == otaTargetExtent),
                "bad_ota_target_range");
        require(scenario != "ota-partial-boot" && scenario != "ota-stock" &&
                    scenario != "ota-old-intact" && scenario != "ota-target-intact", "unexpected_ota_target_read");
        if (offset == otaTarget && ++otaTargetReads == 2 && scenario == "ota-target-unstable") out[0] ^= 1;
    } else if (!erased && otaSourceReads == 2 && offset == 0 && size > sector) {
        require(size == otaTargetExtent, "bad_ota_live_range");
        if (++otaLiveReads == 2 && scenario == "ota-live-unstable") out[0] ^= 1;
    }
    if (profileChecks)
        require(offset + size <= stock::profileStart || offset >= stock::rfStart, "profile_download");
    if (erased && !offset && size == 4096) {
        if (scenario == "stale-boot")
            out[0] = 0xe9;
    } else if (erased) {
        require(offset == verified % flashSize && boot == (verified >= flashSize),
                "bad_read_order");
        verified += size;
        if ((scenario == "readback" && !boot) || (scenario == "final" && boot))
            out[0] ^= 1;
    } else if (offset == 0x3fc000 && ++rfReads == 2 && scenario == "unstable") {
        out[0] ^= 1;
    }
    return ESP_LOADER_SUCCESS;
}

extern "C" esp_loader_error_t esp_loader_flash_erase_region(esp_loader_t*, uint32_t offset,
                                                            uint32_t size) {
    bounds(offset, size);
    if (profileChecks)
        require(offset + size <= stock::profileStart || offset >= stock::rfStart, "profile_erase");
    require(!active && !boot && (erased || (offset == 0 && size == 4096)), "bad_erase_order");
    if (!erased && scenario.starts_with("ota-") && scenario != "ota-old-intact" && scenario != "ota-target-intact")
        require(otaTargetReads == 2 && otaSourceReads == 2 && otaLiveReads == 2, "unverified_ota");
    erased = true;
    require(scenario != "stale-boot" || offset == 0, "continued_after_bad_erase");
    if (scenario == "erase")
        return ESP_LOADER_ERROR_TIMEOUT;
    std::fill_n(flash.data() + offset, size, 0xff);
    return ESP_LOADER_SUCCESS;
}

extern "C" esp_loader_error_t esp_loader_flash_start(esp_loader_t*, esp_loader_flash_cfg_t* cfg) {
    bounds(cfg->offset, cfg->image_size);
    require(!active && erased && !boot && !cfg->skip_verify && !cfg->encrypt &&
                cfg->block_size == 1024,
            "bad_flash_config");
    if (scenario == "start")
        return ESP_LOADER_ERROR_FAIL;
    if (cfg->offset == 0) {
        require(verified == flashSize && cfg->image_size == 4096, "early_commit");
        boot = true;
    }
    active = true;
    written = 0;
    return ESP_LOADER_SUCCESS;
}

extern "C" esp_loader_error_t esp_loader_flash_write(esp_loader_t*, esp_loader_flash_cfg_t* cfg,
                                                     const void* src, uint32_t size) {
    require(active && size == cfg->block_size && written + size <= cfg->image_size, "bad_block");
    if (((scenario == "write" || scenario == "oma-legacy-write") && written == 1024) || (scenario == "commit" && boot))
        return ESP_LOADER_ERROR_TIMEOUT;
    std::memcpy(flash.data() + cfg->offset + written, src, size);
    written += size;
    return ESP_LOADER_SUCCESS;
}

extern "C" esp_loader_error_t esp_loader_flash_finish(esp_loader_t*, esp_loader_flash_cfg_t* cfg) {
    require(active && written == cfg->image_size, "short_write");
    active = false;
    return scenario == "finish" ? ESP_LOADER_ERROR_INVALID_MD5 : ESP_LOADER_SUCCESS;
}
