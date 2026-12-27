#pragma once

#include "maintenance.hpp"

namespace tv::stock {
extern const std::string_view ebootSha256;

// Probe only the 24 bytes at 0x1000. The bounded read includes eboot, not OTA or settings.
size_t applicationLength(View header);
bool intactApplication(View firmware);

// Checks compatibility and integrity, not the origin of the application.
void validateApplication(View firmware, std::string_view version);
} // namespace tv::stock
