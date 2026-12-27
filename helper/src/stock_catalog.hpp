#pragma once

#include "maintenance.hpp"
#include <array>
#include <cstdint>

namespace tv::stock {
inline bool validVersion(std::string_view s) {
    constexpr std::string_view allowed = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._+-";
    return !s.empty() && s.size() <= 32 && allowed.substr(0, allowed.find('.')).find(s.front()) != s.npos &&
           s.find("..") == s.npos && s.find_first_of("0123456789") != s.npos &&
           s.find_first_not_of(allowed) == s.npos;
}

// Version labels are not identities. The device and application hash bind a
// new backup to one TV. Only old, independently pinned archives lack a device.
struct Backup {
    std::string device, application, version;
    bool operator==(const Backup&) const = default;
    std::string key() const {
        return device.empty() ? version : device + "-" + application + "-" + version;
    }
};

// Read compatibility for owner archives made before device-specific backups.
struct Original {
    Firmware kind;
    std::string_view version;
    size_t size;
    std::string_view application, manifest, sums;
};
struct Pins {
    std::string_view filesystem;
    std::array<Original, 2> images;
};
extern const Pins pins;

inline bool isStock(Firmware kind) {
    return kind == Firmware::StockProbe || kind == Firmware::Stock || kind == Firmware::Stock58;
}

inline const Original& original(Firmware kind) {
    for (const auto& image : pins.images)
        if (image.kind == kind) return image;
    throw Error("stock_required");
}
} // namespace tv::stock
