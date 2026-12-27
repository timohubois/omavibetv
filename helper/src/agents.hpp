#pragma once

#include "maintenance.hpp"
#include <ctime>

namespace tv {
Json readTelemetryFile(const fs::path& path);
std::time_t timestamp(const std::string& iso);
Json agentCards(const fs::path& home, const fs::path& state, std::time_t now);
} // namespace tv
