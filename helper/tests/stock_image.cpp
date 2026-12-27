#include "stock_image.hpp"
#include "stock_image_fixture.hpp"

#include <charconv>
#include <cstdio>

using namespace tv;
using namespace tv::stock;
using namespace tv::stock::fixture;

namespace {
void refused(auto check) {
    try {
        check();
    } catch (const Error& e) {
        if (std::string_view(e.what()) == "unknown_firmware") return;
        throw;
    }
    throw Error("unexpected_success");
}

void test() {
    constexpr std::string_view version = "1.0.54";
    const auto image = application(version, 65536);
    const auto header = View(image).subspan(4096, 24);
    require(applicationLength(header) == image.size(), "wrong_length");
    validateApplication(image, version);
    validateApplication(application("0.8.9", 43392), "0.8.9");
    validateApplication(application("2.15.3-rc1+4", 1044464), "2.15.3-rc1+4");

    auto changed = image;
    changed[irom + 32] ^= 1;
    seal(changed);
    validateApplication(changed, version); // Same label and size need not imply identical bytes.

    refused([&] { applicationLength(header.first(23)); });
    refused([&] { applicationLength(View(image).subspan(4096, 25)); });
    for (auto offset : {0, 1, 2, 3, 4, 8, 12}) {
        auto invalid = Image(header.begin(), header.end());
        invalid[offset] ^= 1;
        refused([&] { applicationLength(invalid); });
    }
    for (auto length : {0u, 4096u, 65535u, 1044464u, 1044480u, 0xffffffffu}) {
        auto invalid = Image(header.begin(), header.end());
        word(invalid, 16, length); // Even a legal maximum is impossible for this IROM size.
        refused([&] { applicationLength(invalid); });
    }

    auto reject = [&](View data) { refused([&] { validateApplication(data, version); }); };
    for (auto size : {0u, 4096u, 4119u, 4120u, 65535u}) reject(View(image).first(size));
    for (auto mismatch : {"1.0.5", "0.54", "1.0.55", "", "esp8266-smalltv-st7789"})
        refused([&] { validateApplication(image, mismatch); });
    auto appended = image;
    appended.insert(appended.end() - 1, 16, 0);
    updateCrc(appended);
    reject(appended);

    auto corrupt = image;
    corrupt[irom + 4] ^= 1;
    reject(corrupt);
    for (auto offset : {image.size() - 2, image.size() - 1}) {
        corrupt = image;
        corrupt[offset] ^= 1;
        updateCrc(corrupt); // Padding and ROM checksum are checked independently of CRC.
        reject(corrupt);
    }

    // Keep both checksums correct while changing structure and compatibility evidence.
    auto incompatible = [&](auto mutate) {
        auto invalid = image;
        mutate(invalid);
        seal(invalid);
        reject(invalid);
    };
    const size_t text = image.size() - ram, text1 = text + 8 + textSize;
    const size_t data = text1 + 8 + text1Size, rodata = data + 8 + dataSize;
    for (auto offset : {text, text1, data, rodata}) {
        incompatible([&](Bytes b) { word(b, offset, 0x40110000); });
        incompatible([&](Bytes b) { word(b, offset + 4, 0xffffffff); });
        incompatible([&](Bytes b) { word(b, offset + 4, 0); });
    }
    incompatible([&](Bytes b) { word(b, text1, 0x40100100); }); // overlap
    incompatible([&](Bytes b) { word(b, rodata, 0x3ffe8100); });
    incompatible([&](Bytes b) { word(b, rodata, 0x3ffff000); }); // runs beyond DRAM
    incompatible([](Bytes b) { b[4095] ^= 1; });
    for (size_t i = 8; i < 24; i += 4)
        incompatible([&](Bytes b) { b[irom + i] ^= 1; });
    for (std::string_view marker : {"esp8266-smalltv-st7789", "/themes/u/mini-cl-1-410a37.json",
                                    "/themes/mini/mini.gif"}) {
        incompatible([&](Bytes b) {
            auto pos = std::search(b.begin(), b.end(), marker.begin(), marker.end());
            require(pos != b.end(), "fixture_marker");
            pos[marker.size()] = 'x'; // A substring is not a literal.
        });
    }
    incompatible([&](Bytes b) {
        auto pos = std::search(b.begin(), b.end(), version.begin(), version.end());
        require(pos != b.end(), "fixture_version");
        *pos = '9';
        std::copy(version.begin(), version.end(), b.begin() + irom + 48); // Wrong section.
    });
    incompatible([](Bytes b) {
        constexpr std::string_view product = "\"product\":\"omavibetv\"";
        std::copy(product.begin(), product.end(), b.begin() + irom + 48);
    });
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 4 && std::string_view(argv[1]) == "--generate") {
        const std::string_view arg = argv[3];
        size_t size = 0;
        auto [end, error] = std::from_chars(arg.begin(), arg.end(), size);
        require(error == std::errc{} && end == arg.end(), "invalid_size");
        const auto image = application(argv[2], size);
        require(std::fwrite(image.data(), 1, size, stdout) == size, "write_failed");
        return 0;
    }
    require(argc == 1, "usage: stock-image-test [--generate VERSION SIZE]");
    test();
    std::puts("Stock application structure, checksums and compatibility checks passed");
    return 0;
} catch (const Error& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
