#include "stock_extract.hpp"
#include "stock.hpp"
#include "stock_image.hpp"

#include <algorithm>

namespace tv::stock {
namespace {
constexpr uint32_t otaTarget = 0x100000, otaSource = 0x200000;

void read(Session& session, uint32_t offset, Bytes out) {
    if (esp_loader_flash_read(&session.loader, out.data(), offset, out.size()) != ESP_LOADER_SUCCESS)
        throw TransferError("read_failed");
}

std::array<unsigned char, 24> readHeader(Session& session, uint32_t offset) {
    std::array<unsigned char, 24> header{};
    read(session, offset + sector, header);
    return header;
}

void checkRepeat(Session& session, uint32_t offset, View first) {
    std::vector<unsigned char> second(first.size());
    read(session, offset, second);
    require(std::ranges::equal(first, second), "readback_mismatch");
}

std::vector<unsigned char> readImage(Session& session, View header, size_t length, bool repeat,
                                    std::string_view version) {
    // Never use the flash capacity or a filesystem boundary as a read length.
    std::vector<unsigned char> app(length);
    read(session, 0, app);
    require(std::ranges::equal(header, View(app).subspan(sector, header.size())), "unknown_firmware");
    if (!version.empty()) validateApplication(app, version);
    if (repeat) checkRepeat(session, 0, app);
    return app;
}

size_t probeLength(View header) {
    try {
        return applicationLength(header);
    } catch (const Error&) {
        // A torn OTA can leave the application's header unreadable.
        return 0;
    }
}

bool pinnedCustom(size_t length, std::string_view digest = {}) {
    const auto matches = [&](ImagePin pin) {
        return length == pin.size && (digest.empty() || digest == pin.digest);
    };
    if (std::ranges::any_of(earlierOma, matches)) return true;
    for (int i = int(Firmware::Legacy); i <= int(Firmware::Oma); ++i) {
        const auto kind = static_cast<Firmware>(i);
        if (matches({imageSize(kind), imageHash(kind)})) return true;
    }
    return false;
}

std::vector<unsigned char> readOtaImage(Session& session, uint32_t offset, View eboot) {
    const auto header = readHeader(session, offset);
    const size_t length = probeLength(header);
    require(pinnedCustom(length), "unknown_firmware");
    std::vector<unsigned char> app((length + sector - 1) / sector * sector);
    read(session, offset, app);
    const View image(app);
    require(std::ranges::equal(header, image.subspan(sector, header.size())), "readback_mismatch");
    require(std::ranges::equal(eboot, image.first(sector)) &&
                std::ranges::all_of(image.subspan(length), [](auto b) { return b == 0xff; }) &&
                pinnedCustom(length, hash(image.first(length))),
            "unknown_firmware");
    checkRepeat(session, offset, image);
    return app;
}

bool bitsStillSet(View actual, View expected) {
    return std::ranges::equal(actual, expected, [](auto a, auto b) { return (a & b) == b; });
}

bool interruptedCopy(View active, View target, View source) {
    // Eboot skips the identical boot sector and then erases/writes in ascending
    // sector order. Find the longest exact new prefix and longest exact old
    // suffix. Untouched bytes outside either image's padded extent aren't evidence.
    size_t prefix = sector;
    while (prefix < target.size() &&
           std::ranges::equal(active.subspan(prefix, sector), target.subspan(prefix, sector)))
        prefix += sector;
    size_t suffix = std::min(target.size(), source.size());
    while (suffix > sector && std::ranges::equal(active.subspan(suffix - sector, sector),
                                                  source.subspan(suffix - sector, sector)))
        suffix -= sector;

    if (suffix <= prefix) {
        // A sector that matches both images doesn't prove the copy started.
        const auto overlap = std::min(prefix, source.size());
        return !std::ranges::equal(target.first(overlap), source.first(overlap));
    }
    if (suffix != prefix + sector) return false;

    // A partial erase can leave old zero bits set to one. A partial write
    // from erased flash can leave some intended zero bits still at one.
    const auto torn = active.subspan(prefix, sector);
    return bitsStillSet(torn, source.subspan(prefix, sector)) ||
           bitsStillSet(torn, target.subspan(prefix, sector));
}
} // namespace

std::vector<unsigned char> readApplication(Session& session, bool repeat) {
    require(session.source == Firmware::StockProbe, "stock_required");
    require(validVersion(session.stockVersion), "unknown_firmware");
    const auto header = readHeader(session, 0);
    return readImage(session, header, applicationLength(header), repeat, session.stockVersion);
}

// Resume has no trustworthy greeting. Accept the backed-up executable, a
// pinned OmaVibeTV build, or affirmative evidence of an interrupted OTA copy.
void checkResumeApplication(Session& session, View boot, View eboot, std::string_view original) {
    const auto header = readHeader(session, 0);
    const auto length = probeLength(header);
    std::vector<unsigned char> app;
    if (length) {
        app = readImage(session, header, length, true, {});
        require(std::ranges::equal(boot, View(app).first(boot.size())), "readback_mismatch");
        std::ranges::copy(eboot, app.begin());
        const auto digest = hash(app);
        if (digest == original || pinnedCustom(length, digest)) return;
        // A torn header can still parse with a changed CRC or length. But
        // never let stale staging authorize another intact executable.
        require(!intactApplication(app), "unknown_firmware");
    }

    // OTA never rewrites an identical eboot. Don't probe stock's filesystem
    // until the target at the exact OTA staging offset is pinned and stable.
    require(std::ranges::equal(boot, eboot), "unknown_firmware");
    const auto target = readOtaImage(session, otaTarget, eboot);
    const auto source = readOtaImage(session, otaSource, eboot);
    require(source != target, "unknown_firmware");

    std::vector<unsigned char> active(target.size());
    read(session, 0, active);
    const View live(active);
    const auto overlap = std::min(app.size(), active.size());
    require(std::ranges::equal(boot, live.first(sector)) &&
                std::ranges::equal(header, live.subspan(sector, header.size())) &&
                std::ranges::equal(View(app).first(overlap), live.first(overlap)),
            "readback_mismatch");
    checkRepeat(session, 0, live);
    require(interruptedCopy(live, target, source), "unknown_firmware");
}
} // namespace tv::stock
