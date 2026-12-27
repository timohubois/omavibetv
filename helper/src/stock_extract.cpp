#include "stock_extract.hpp"

namespace tv::stock {
namespace {
struct Extent {
    uint32_t offset, size;
    std::array<unsigned char, 16> md5;
};

// Only the verified Mini Classic layout. Skip the LittleFS links at the
// start of the second and third GIF blocks. Keep ESP8266 SPI reads word-aligned:
// the final 4490 bytes plus two erased bytes are pinned as a single range.
constexpr Extent assets[] = {
    {0x34e000, 656, {0xaf, 0x47, 0x4f, 0x24, 0x36, 0x9b, 0x14, 0x8e,
                     0x58, 0xd6, 0x5f, 0x8a, 0xa3, 0x77, 0xcb, 0xd7}},
    {0x354000, 8192, {0x11, 0x04, 0xc6, 0xe0, 0x9d, 0x45, 0x81, 0x88,
                      0xbb, 0xb1, 0x40, 0x7e, 0xa8, 0x44, 0x80, 0x59}},
    {0x356004, 8188, {0x78, 0xfe, 0x5f, 0xfa, 0xca, 0xc6, 0xaf, 0x40,
                      0x76, 0x14, 0x29, 0x7e, 0x41, 0xf7, 0xdf, 0x0e}},
    {0x358008, 4492, {0x1d, 0xf1, 0x46, 0x3b, 0xee, 0x09, 0x4c, 0x9b,
                      0xf5, 0xeb, 0x0c, 0x3c, 0x62, 0x11, 0x4d, 0xb7}},
};
constexpr auto unavailable = "stock_assets_unavailable";
} // namespace

void extractAssets(Session& session, Originals& result) {
    auto read = [&](uint32_t offset, Bytes out) {
        if (esp_loader_flash_read(&session.loader, out.data(), offset, out.size()) != ESP_LOADER_SUCCESS)
            throw TransferError("read_failed");
    };

    // Check *all* ranges on target before transferring any filesystem bytes.
    // The stub checksum is a layout guard, not a substitute for the SHA-256 pins.
    for (const auto& asset : assets)
        require(assetChecksum(session.loader, asset.offset, asset.size) == asset.md5, unavailable);

    result.spec.resize(assets[0].size);
    read(assets[0].offset, result.spec);
    require(hash(result.spec) == "405a03eb7f1b6b55ddf8bfbf1365d6b8bff6587e2129d5297a82859c43ea970e",
            unavailable);

    for (const auto& part : std::span(assets).subspan(1)) {
        result.gif.resize(result.gif.size() + part.size);
        read(part.offset, Bytes(result.gif).last(part.size));
    }
    constexpr size_t gifSize = 20870;
    require(result.gif.size() == gifSize + 2 && result.gif[gifSize] == 0xff &&
                result.gif[gifSize + 1] == 0xff, unavailable);
    result.gif.resize(gifSize);
    require(hash(result.gif) == "146563e7d7ce76589f50ea80977c1f8cb32a15468a4a9f3da4152c4de1b37230",
            unavailable);
}
} // namespace tv::stock
