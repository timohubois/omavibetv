#pragma once

#include "maintenance.hpp"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace tv::stock::fixture {
// No executable code or vendor assets. Use the same synthetic eboot as tests/fixture.cpp.
using Image = std::vector<unsigned char>;
constexpr size_t irom = 0x1010;
constexpr size_t textSize = 257, text1Size = 28673, dataSize = 2048, rodataSize = 8192;
constexpr size_t tail = 14; // zero padding plus checksum
constexpr size_t ram = 4 * 8 + textSize + text1Size + dataSize + rodataSize + tail;

inline void word(Bytes image, size_t offset, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        image[offset + i] = static_cast<unsigned char>(value >> (8 * i));
}

inline void updateCrc(Bytes image) {
    word(image, irom, 0);
    word(image, irom + 4, 0);
    uint32_t crc = 0xffffffff;
    for (auto byte : image) {
        for (int mask = 128; mask; mask >>= 1) {
            bool feedback = bool(crc >> 31) != bool(byte & mask);
            crc <<= 1;
            if (feedback) crc ^= 0x04c11db7;
        }
    }
    word(image, irom, image.size());
    word(image, irom + 4, crc);
}

inline void seal(Bytes image) {
    unsigned char checksum = 0xef;
    size_t cursor = irom;
    for (auto length : {image.size() - irom - ram, textSize, text1Size, dataSize, rodataSize}) {
        for (auto byte : image.subspan(cursor, length).subspan(cursor == irom ? 8 : 0))
            checksum ^= byte;
        cursor += length + 8;
    }
    image.back() = checksum;
    updateCrc(image);
}

inline Image application(std::string_view version, size_t size = 481840) {
    require(size >= irom + ram + 64 && size <= 1044464 && size % 16 == 0 && version.size() <= 32,
            "invalid_fixture");
    Image image(size);
    for (size_t i = 0; i < 4096; ++i)
        image[i] = static_cast<unsigned char>(i);
    word(image, 0x1000, 0x400205e9);
    word(image, 0x1004, 0x401000c0);
    size_t offset = 0x1008;
    auto segment = [&](uint32_t address, size_t length) {
        word(image, offset, address);
        word(image, offset + 4, length);
        offset += 8 + length;
    };
    segment(0x40201010, size - irom - ram);
    word(image, irom + 8, 0x40400000);
    word(image, irom + 12, 0x405fa000);
    word(image, irom + 16, 8192);
    word(image, irom + 20, 256);
    segment(0x40100000, textSize);
    segment(0x40100104, text1Size);
    segment(0x3ffe8000, dataSize);
    segment(0x3ffe8840, rodataSize);
    auto out = image.begin() + offset - rodataSize + 1;
    for (std::string_view literal : {std::string_view("esp8266-smalltv-st7789"), version,
                                     std::string_view("/themes/u/mini-cl-1-410a37.json"),
                                     std::string_view("/themes/mini/mini.gif")})
        out = std::copy(literal.begin(), literal.end(), out) + 1;
    seal(image);
    return image;
}
} // namespace tv::stock::fixture
