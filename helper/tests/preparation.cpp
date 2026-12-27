// Offline transport: real stock pins, an explicitly supplied local ZIP, no serial library.
#include "stock.hpp"
#include "stock_extract.hpp"
#include "stock_image_fixture.hpp"

#include <algorithm>
#include <cstdio>
#include <glib.h>
#include <sys/stat.h>

namespace tv {
namespace {
constexpr std::string_view id = "0123456789abcdef0123456789abcdef";
constexpr uint32_t offsets[] = {0x34e000, 0x354000, 0x356004, 0x358008};
constexpr uint32_t lengths[] = {656, 8192, 8188, 4492};
std::string mode;
stock::Images reference;
unsigned sessions, reads, checks, restarts;

View asset(unsigned index, uint32_t address, uint32_t size) {
    require(index < 4 && offsets[index] == address && lengths[index] == size, "unexpected_range");
    return View(reference.filesystem).subspan(address - stock::fsStart, size);
}
} // namespace

void withSession(const fs::path&, unsigned rate, bool resume, const std::function<void(Session&)>& action) {
    require(++sessions == 1 && rate == 460800 && !resume, "unexpected_session");
    esp_loader_t loader{};
    Session session{loader, std::string(id), []() -> Json {
        ++restarts;
        if (mode == "reset") throw Error("reset_unconfirmed");
        return {{"kind", "hello"}, {"board", stock::board}, {"firmware", reference.backup.version},
                {"capabilities", {{"display", {{"widthPx", 240}, {"heightPx", 240}}}}}};
    }, mode == "custom" ? Firmware::Oma : Firmware::StockProbe, {}};
    if (mode == "swap") session.id[0] = '9';
    session.stockVersion = reference.backup.version;
    action(session);
    require(session.restarted && !session.destructive, "unexpected_restart");
}

std::array<unsigned char, 16> stock::assetChecksum(esp_loader_t&, uint32_t offset, uint32_t size) {
    require(reads == 2, "unexpected_check");
    const auto data = asset(checks++, offset, size);
    GChecksum* sum = g_checksum_new(G_CHECKSUM_MD5);
    g_checksum_update(sum, data.data(), data.size());
    std::array<unsigned char, 16> digest{};
    gsize n = digest.size();
    g_checksum_get_digest(sum, digest.data(), &n);
    g_checksum_free(sum);
    if (mode == "mismatch" + std::to_string(checks)) digest[0] ^= 1;
    return digest;
}

extern "C" esp_loader_error_t esp_loader_flash_read(esp_loader_t*, uint8_t* out, uint32_t offset,
                                                     uint32_t size) {
    if (offset == 0x1000 && size == 24) {
        require(!reads, "unexpected_header");
        std::copy_n(reference.firmware.begin() + offset, size, out);
        if (mode == "length") std::fill_n(out + 16, 4, 0xff);
        return ESP_LOADER_SUCCESS;
    }
    if (++reads <= 2) {
        require(!offset && size == reference.firmware.size(), "unexpected_application");
        std::ranges::copy(reference.firmware, out);
        if (mode == "unknown" || (mode == "unstable" && reads == 2)) out[0] ^= 1;
    } else {
        require(checks == 4, "unverified_read");
        std::ranges::copy(asset(reads - 3, offset, size), out);
        if (mode == "corrupt" + std::to_string(reads - 2)) out[0] ^= 1;
        if (mode == "padding" && reads == 6) out[size - 1] = 0;
        if (mode == "transfer") return ESP_LOADER_ERROR_FAIL;
    }
    return ESP_LOADER_SUCCESS;
}
} // namespace tv

int main(int argc, char** argv) {
    using namespace tv;
    umask(0077);
    if (argc != 3) return 2;
    reference = stock::load(argv[1]);
    mode = argv[2];
    // Try an unseen release without inventing a firmware pin. Reuse only
    // the local reference's eboot and factory assets; no executable runs.
    if (mode == "synthetic") {
        auto app = stock::fixture::application("1.0.54", 488000);
        std::copy_n(reference.firmware.begin(), stock::sector, app.begin());
        stock::fixture::updateCrc(app);
        reference.firmware = std::move(app);
        reference.backup.version = "1.0.54";
    }
    Json result;
    try {
        result = stock::prepare("fixture", std::string(id));
    } catch (const Error& e) {
        result = {{"error", e.what()}};
    }
    result["sessions"] = sessions;
    result["reads"] = reads;
    result["checks"] = checks;
    result["restarts"] = restarts;
    puts(result.dump().c_str());
}
