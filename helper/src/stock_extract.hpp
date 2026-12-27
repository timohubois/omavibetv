#pragma once

#include "usb.hpp"
#include <vector>

namespace tv::stock {
struct Originals {
    std::vector<unsigned char> firmware, spec, gif;
};

// No filesystem reads until the bounded executable has passed validation.
std::vector<unsigned char> readApplication(Session& session, bool repeat);
void checkResumeApplication(Session& session, View boot, View eboot, std::string_view original);
void extractAssets(Session& session, Originals& result);
std::array<unsigned char, 16> assetChecksum(esp_loader_t& loader, uint32_t offset, uint32_t size);
} // namespace tv::stock
