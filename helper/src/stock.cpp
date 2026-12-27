#include "stock.hpp"
#include "stock_image.hpp"

#include <algorithm>
#include <array>

namespace tv::stock {
void checkRange(size_t offset, size_t size) {
    require(size && offset < flashSize && size <= flashSize - offset, "invalid_range");
}

void checkChange(size_t offset, size_t size) {
    checkRange(offset, size);
    require(offset % sector == 0 && size % sector == 0, "unaligned_change");
    require(offset + size <= rfStart || offset >= sdkStart, "calibration_protected");
}

namespace {
// Both applications must fit the ESP8266's first mapped MiB. Their actual
// lengths are not partition boundaries.
static_assert(omaSize > sector && omaSize <= 0x100000 &&
              0x100000 <= fsStart && fsEnd <= rfStart &&
              fsStart % sector == 0 && fsEnd % sector == 0);

void verifyFlash(Target& target, View expected, const char* phase, const ProfileChecksum* saved, const auto& progress) {
    constexpr size_t chunk = 256 * 1024;
    std::vector<unsigned char> scratch(chunk);
    progress(phase, 0, expected.size());
    for (size_t pos = 0; pos < expected.size();) {
        // Compare the retained EEPROM sector on the stub. Never download credentials.
        auto n = std::min(chunk, expected.size() - pos);
        if (saved && pos == profileStart) {
            require(target.profileChecksum() == *saved, "profile_changed");
            n = sector;
        } else {
            if (saved && pos < profileStart)
                n = std::min(n, profileStart - pos);
            target.read(pos, Bytes(scratch).first(n));
            require(std::equal(scratch.begin(), scratch.begin() + n, expected.begin() + pos),
                    "readback_mismatch");
        }
        pos += n;
        progress(phase, pos, expected.size());
    }
}
} // namespace

void restore(const Images& images, std::string_view expectedId, Target& target, bool keepProfile, bool report) {
    auto progress = [report](const char* phase, size_t done, size_t total) {
        if (report) emit({{"event", "restore"}, {"phase", phase}, {"bytes", done}, {"total", total}});
    };
    validateId(expectedId);
    const bool install = images.kind == Firmware::Oma;
    require(!keepProfile || install, "invalid_operation");
    require((install || isStock(images.kind)) &&
                images.firmware.size() > sector &&
                images.firmware.size() <= 0x100000 &&
                images.filesystem.size() == (install ? 0 : fsEnd - fsStart),
            "invalid_image_size");
    if (!install) require(hash(images.filesystem) == pins.filesystem, "package_digest_mismatch");
    if (images.kind == Firmware::StockProbe) {
        validateId(images.backup.device);
        validateApplication(images.firmware, images.backup.version);
        require(hash(images.firmware) == images.backup.application, "package_digest_mismatch");
    } else {
        require(images.firmware.size() == imageSize(images.kind), "invalid_image_size");
        checkApp(images.firmware, images.kind);
    }
    const size_t appEnd = (images.firmware.size() + sector - 1) / sector * sector;
    auto identity = target.identify();
    require(identity.id == expectedId, "wrong_device");
    require(identity.model == board, "unsupported_board");
    require(identity.capacity == flashSize, "unsupported_flash");

    // Construct the complete expected state in RAM. No old settings, OTA data,
    // alignment gaps, EEPROM or SDK parameters are copied from the target.
    std::vector<unsigned char> expected(flashSize, 0xff);
    Bytes bytes(expected);
    std::copy(images.filesystem.begin(), images.filesystem.end(), bytes.begin() + fsStart);
    std::copy(images.firmware.begin() + sector, images.firmware.end(), bytes.begin() + sector);
    target.read(rfStart, bytes.subspan(rfStart, sector));
    std::array<unsigned char, sector> calibration;
    target.read(rfStart, calibration);
    require(std::equal(calibration.begin(), calibration.end(), bytes.begin() + rfStart),
            "calibration_reads_disagree");

    // Invalidate eboot first. Never erase the unit's own RF calibration sector.
    // After any failure, stop: do not automatically reboot or retry writes.
    ProfileChecksum saved{};
    if (keepProfile) {
        saved = target.profileChecksum();
        require(saved == target.profileChecksum(), "profile_changed");
    }
    const size_t eraseEnd = keepProfile ? profileStart : rfStart;
    const size_t eraseBytes = eraseEnd + flashSize - sdkStart;
    progress("erase", 0, eraseBytes);
    target.erase(0, sector);
    target.erase(sector, eraseEnd - sector);
    progress("erase", eraseEnd, eraseBytes);
    target.erase(sdkStart, flashSize - sdkStart);
    progress("erase", eraseBytes, eraseBytes);

    auto write = [&](const char* phase, size_t offset, size_t end) {
        progress(phase, 0, end - offset);
        for (size_t pos = offset; pos < end;) {
            size_t count = std::min<size_t>(64 * 1024, end - pos);
            target.program(pos, bytes.subspan(pos, count));
            pos += count;
            progress(phase, pos - offset, end - offset);
        }
    };
    if (!install)
        write("filesystem", fsStart, fsEnd);
    write("application", sector, appEnd);
    verifyFlash(target, bytes, "verify_before_bootloader", keepProfile ? &saved : nullptr, progress);

    std::copy_n(images.firmware.begin(), sector, bytes.begin());
    write("bootloader", 0, sector);
    verifyFlash(target, bytes, "verify_final", keepProfile ? &saved : nullptr, progress);
    const auto boot = target.rebootAndHello();
    validateBoard(boot, images.kind);
    if (!install) require(boot.at("firmware") == images.backup.version, "unexpected_firmware");
}
} // namespace tv::stock
