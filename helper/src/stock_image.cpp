#include "stock_image.hpp"
#include "stock.hpp"

#include <algorithm>
#include <cstdint>

namespace tv::stock {
namespace {
constexpr auto refusal = "unknown_firmware";
constexpr uint32_t flash = 0x40200000, iram = 0x40100000, dram = 0x3ffe8000;
constexpr size_t iramSize = 0x8000, dramSize = 0x14000;
constexpr size_t entryOffset = 0xc0;
constexpr size_t metadata = sector + 16;

// elf2bin.py packs headers immediately after the previous payload, even when unaligned.
uint32_t word(View data, size_t i) {
    return uint32_t(data[i]) | uint32_t(data[i + 1]) << 8 |
           uint32_t(data[i + 2]) << 16 | uint32_t(data[i + 3]) << 24;
}

uint32_t imageCrc(View firmware) {
    // The Arduino tools fill in both metadata words *after* computing both checksums.
    uint32_t crc = 0xffffffff;
    for (size_t i = 0; i < firmware.size(); ++i) {
        if (i < metadata || i >= metadata + 8)
            crc ^= uint32_t(firmware[i]) << 24;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc << 1) ^ ((crc & 0x80000000) ? 0x04c11db7 : 0);
    }
    return crc;
}

struct Segment {
    uint32_t address;
    View bytes;
};

Segment takeSegment(View& rest) {
    require(rest.size() >= 8, refusal);
    const auto address = word(rest, 0), length = word(rest, 4);
    require(length && length <= rest.size() - 8, refusal);
    const auto bytes = rest.subspan(8, length);
    rest = rest.subspan(8 + length);
    return {address, bytes};
}

bool hasGeometry(View code) {
    // The aligned LittleFS literal pool from eagle.flash.4m2m.ld.
    for (size_t i = 8; i + 16 <= code.size(); i += 4) {
        if (word(code, i) == flash + fsStart && word(code, i + 4) == flash + fsEnd &&
            word(code, i + 8) == 8192 && word(code, i + 12) == 256)
            return true;
    }
    return false;
}

bool hasLiteral(std::string_view strings, std::string_view value) {
    for (size_t i = strings.find(value); i != strings.npos; i = strings.find(value, i + 1)) {
        const auto end = i + value.size();
        if ((!i || !strings[i - 1]) && end < strings.size() && !strings[end])
            return true;
    }
    return false;
}
} // namespace

size_t applicationLength(View header) {
    // ESP8266, five sections, DIO, 4 MiB at 40 MHz, Arduino app_entry and mapped IROM.
    require(header.size() == 24 && word(header, 0) == 0x400205e9 &&
                word(header, 4) == iram + entryOffset && word(header, 8) == flash + metadata,
            refusal);
    const size_t irom = word(header, 12), length = word(header, 16);
    constexpr size_t framing = sector + 8 + 5 * 8;
    require(length <= 1044464 && length % 16 == 0 && irom >= 24 && irom % 4 == 0 &&
                irom < length && length > framing + irom + entryOffset &&
                length <= framing + irom + iramSize + dramSize + 16,
            refusal);
    return length;
}

bool intactApplication(View firmware) {
    return firmware.size() >= metadata + 8 && word(firmware, metadata) == firmware.size() &&
           imageCrc(firmware) == word(firmware, metadata + 4);
}

void validateApplication(View firmware, std::string_view version) {
    require(validVersion(version) && version != board && firmware.size() >= sector + 24 &&
                applicationLength(firmware.subspan(sector, 24)) == firmware.size() &&
                hash(firmware.first(sector)) == ebootSha256,
            refusal);

    auto rest = firmware.subspan(sector + 8);
    const auto irom = takeSegment(rest);
    const auto text = takeSegment(rest);
    const auto text1 = takeSegment(rest);
    const auto data = takeSegment(rest);
    const auto rodata = takeSegment(rest);
    // .text1 follows the aligned end of .text. Unstored .noinit can separate .data and .rodata.
    require(text.address == iram && text.bytes.size() > entryOffset &&
                text1.address == iram + ((text.bytes.size() + 3) & ~size_t(3)) &&
                text1.address - iram + text1.bytes.size() <= iramSize &&
                data.address == dram && data.bytes.size() % 4 == 0 &&
                rodata.address >= dram + data.bytes.size() && rodata.address % 4 == 0 &&
                rodata.bytes.size() % 4 == 0 && rodata.address <= dram + dramSize - rodata.bytes.size(),
            refusal);

    unsigned char checksum = 0xef;
    for (auto payload : {irom.bytes.subspan(8), text.bytes, text1.bytes, data.bytes, rodata.bytes})
        for (auto byte : payload)
            checksum ^= byte;
    require(!rest.empty() && rest.size() <= 16 && rest.back() == checksum &&
                std::all_of(rest.begin(), rest.end() - 1, [](auto b) { return b == 0; }) &&
                intactApplication(firmware),
            refusal);

    const std::string_view strings(reinterpret_cast<const char*>(rodata.bytes.data()), rodata.bytes.size());
    const std::string_view image(reinterpret_cast<const char*>(firmware.data()), firmware.size());
    require(hasGeometry(irom.bytes) && hasLiteral(strings, board) && hasLiteral(strings, version) &&
                hasLiteral(strings, "/themes/u/mini-cl-1-410a37.json") &&
                hasLiteral(strings, "/themes/mini/mini.gif") &&
                image.find("omavibetv") == image.npos && image.find("OmaVibeTV") == image.npos,
            refusal);
}
} // namespace tv::stock
