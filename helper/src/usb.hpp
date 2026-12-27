#pragma once

#include "maintenance.hpp"
#include <esp_loader.h>
#include <functional>
#include <array>

namespace tv {
// UART register replies have no payload checksum. Compare the entire OTP
// tuple before reducing it to a MAC address (which discards some bits).
inline std::string verifiedDeviceId(auto read) {
    auto tuple = [&] { return std::array{read(0x3ff00050), read(0x3ff00054), read(0x3ff0005c)}; };
    const auto words = tuple();
    require(words == tuple(), "device_identity_failed");
    return deviceId(words[0], words[1], words[2]);
}

// Created only after exclusive access, ESP8266 stub, capacity and OTP checks.
// Normal mode requires a supported hello. Resume requires a prior receipt.
struct Session {
    esp_loader_t& loader;
    std::string id;
    std::function<Json()> reboot;
    Firmware source;
    std::function<Json(const Json&)> exchange;
    bool destructive = false;
    bool restarted = false;
    std::string stockVersion{};

    Json restart() {
        restarted = true;
        return reboot();
    }
};

void withSession(const fs::path& port, unsigned rate, bool resume,
                 const std::function<void(Session&)>& action);
std::array<unsigned char, 16> checksumSector(esp_loader_t& loader, uint32_t offset);
void checkCancellation();
ImagePin verifyApplication(Session& session);
bool syncAfterBoot(Session& session, const Json& profile);
} // namespace tv
