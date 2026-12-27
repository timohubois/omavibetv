#pragma once

#include <stdint.h>
#include <time.h>

namespace tv {
struct DateStyle {
    char language[3] = "en";
    uint8_t order = 0; // 0: day first, 1: month first, 2: ISO year first
};

void formatDate(char (&label)[32], const tm& date, const DateStyle& style, bool withYear = false);
} // namespace tv
