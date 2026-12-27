#pragma once

#include "maintenance.hpp"

namespace tv {
// Collect just the requested view. Missing/stale data clears the previous reading.
Json telemetry(std::string_view action, bool* needsPin = nullptr, bool allowAutoLocation = false);
} // namespace tv
