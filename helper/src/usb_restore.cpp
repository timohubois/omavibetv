#include "stock.hpp"
#include "usb.hpp"
#include "stock_extract.hpp"

#include <algorithm>
#include <array>
#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>

namespace tv {
namespace {
using stock::recoveryDir;

std::string markerSuffix(const stock::Backup& backup) {
    return "-" + backup.application + "-" + std::string(stock::pins.filesystem) +
           (backup.device.empty() ? "" : "-" + backup.version);
}

std::string receiptKey(const std::string& id, const std::string& suffix) {
    for (const auto& app : stock::pins.images) {
        const stock::Backup legacy{"", std::string(app.application), std::string(app.version)};
        if (suffix == markerSuffix(legacy)) return legacy.key();
    }
    // The full label is retained for offline recovery, even if the package
    // itself is missing. Do not select a ZIP by label or directory order.
    constexpr auto unsafe = "unsafe_recovery_state";
    constexpr size_t versionAt = 1 + 64 + 1 + 64 + 1;
    require(suffix.size() > versionAt, unsafe);
    const stock::Backup backup{id, suffix.substr(1, 64), suffix.substr(versionAt)};
    require(backup.application.find_first_not_of("0123456789abcdef") == std::string::npos &&
                stock::validVersion(backup.version) && markerSuffix(backup) == suffix, unsafe);
    return backup.key();
}

// A marker is evidence of a prior local preflight, not a credential. It contains
// no flash data, and never substitutes for comparing the OTP ID on every retry.
class PendingRestore {
    std::string id, name, installed;
    int fd = -1;

  public:
    const stock::Backup& backup;
    PendingRestore(const std::string& device, const stock::Backup& original)
        : id(device), name(id + markerSuffix(original) + ".pending"),
          installed(id + markerSuffix(original) + ".installed"), backup(original) {
        const auto directory = recoveryDir();
        require(directory.is_absolute(), "recovery_state_unavailable");
        std::error_code ec;
        fs::create_directories(directory, ec);
        require(!ec, "recovery_state_unavailable");
        fd = open(directory.c_str(), O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        struct stat st{};
        if (fd < 0 || fstat(fd, &st) || st.st_uid != geteuid() || (st.st_mode & 0077)) {
            if (fd >= 0)
                close(fd);
            throw Error("unsafe_recovery_state");
        }
    }

    PendingRestore(const PendingRestore&) = delete;
    ~PendingRestore() { close(fd); }

    bool exists(const std::string& path) const {
        struct stat st{};
        if (fstatat(fd, path.c_str(), &st, AT_SYMLINK_NOFOLLOW)) {
            require(errno == ENOENT, "recovery_state_unavailable");
            return false;
        }
        require(S_ISDIR(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 0077),
                "unsafe_recovery_state");
        return true;
    }

    void check(bool resume, bool needsReceipt = false) const {
        // Reject even unfamiliar or malformed competing receipts for this TV.
        // Confirm that the directory we pinned is still the owner's ledger.
        struct stat saved{}, current{};
        require(fstat(fd, &saved) == 0 && lstat(recoveryDir().c_str(), &current) == 0 &&
                    current.st_dev == saved.st_dev && current.st_ino == saved.st_ino &&
                    current.st_uid == geteuid() && !(current.st_mode & 0077), "unsafe_recovery_state");
        for (const auto& entry : fs::directory_iterator(recoveryDir())) {
            const auto leaf = entry.path().filename().string();
            if (leaf.starts_with(id + "-") && (leaf.ends_with(".pending") || leaf.ends_with(".installed")))
                require(leaf == name || leaf == installed, "unsafe_recovery_state");
        }
        const bool pending = exists(name);
        const bool custom = exists(installed);
        require(!(pending && custom), "unsafe_recovery_state");
        if (resume)
            require(pending || custom, "no_pending_restore");
        else
            require(!pending, "restore_pending");
        if (needsReceipt && !resume) require(custom, "no_pending_restore");
    }

    void begin(bool resume, bool needsReceipt) const {
        check(resume, needsReceipt);
        if (exists(installed)) {
            require(renameat2(fd, installed.c_str(), fd, name.c_str(), RENAME_NOREPLACE) == 0,
                    "marker_create_failed");
        } else if (!resume) {
            require(mkdirat(fd, name.c_str(), 0700) == 0, "marker_create_failed");
        }
        // Persist both the receipt and the recovery directories on a first install.
        require(fsync(fd) == 0, "marker_sync_failed");
        for (auto path : {"..", "../.."}) {
            int parent = openat(fd, path, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
            require(parent >= 0, "marker_sync_failed");
            const int rc = fsync(parent);
            close(parent);
            require(rc == 0, "marker_sync_failed");
        }
    }

    void complete(bool custom) const {
        // Keep a ROM recovery path even if a later boot fails. A failed
        // promotion leaves the original .pending receipt usable.
        if (custom)
            require(renameat2(fd, name.c_str(), fd, installed.c_str(), RENAME_NOREPLACE) == 0,
                    "marker_update_failed");
        else
            require(unlinkat(fd, name.c_str(), AT_REMOVEDIR) == 0, "marker_cleanup_failed");
        require(fsync(fd) == 0, "marker_sync_failed");
    }
};

class UsbTarget final : public stock::Target {
    Session& session;
    const PendingRestore& pending;
    const bool resume;
    const fs::path& recovery;
    View eboot;

    // A restored/stale ledger must not authorize replacing a different live
    // stock build. A missing hello is not evidence that the chip is blank.
    void checkResumeSource() {
        std::array<unsigned char, stock::sector> boot, repeat;
        read(0, boot);
        read(0, repeat);
        require(boot == repeat, "readback_mismatch");
        // Programming invalidates eboot first and restores it last. While
        // it is fully erased the rest can genuinely be incomplete.
        if (std::ranges::all_of(boot, [](auto b) { return b == 0xff; })) return;
        // An interrupted erase/write of the shared eboot can leave some
        // bits at 1. In that case the application still has to match.
        for (size_t i = 0; i < boot.size(); ++i)
            require((boot[i] & eboot[i]) == eboot[i], "unknown_firmware");
        stock::checkResumeApplication(session, boot, eboot, pending.backup.application);
    }

  public:
    UsbTarget(Session& session, const PendingRestore& pending, bool resume, const fs::path& recovery,
              View original)
        : session(session), pending(pending), resume(resume), recovery(recovery),
          eboot(original.first(stock::sector)) {}

    stock::Identity identify() override {
        // withSession checked the ESP8266, RAM stub and physical flash size.
        // Establish model via supported hello + exact image, or the receipt
        // from that same preflight when the application can no longer boot.
        if (resume) {
            checkResumeSource();
        } else if (stock::isStock(session.source)) {
            require(!pending.backup.device.empty() && session.stockVersion == pending.backup.version,
                    "package_digest_mismatch");
            const auto app = stock::readApplication(session, true);
            require(hash(app) == pending.backup.application, "package_digest_mismatch");
        } else {
            verifyApplication(session);
        }
        return {session.id, std::string(stock::board), flashSize};
    }

    void erase(size_t offset, size_t length) override {
        stock::checkChange(offset, length);
        const bool first = !session.destructive;
        if (first) {
            require(offset == 0 && length == stock::sector, "unsafe_first_erase");
            // The archive may have disappeared during the lengthy USB checks.
            // Reopen it before marking the first destructive operation.
            stock::requireStoredRecovery(recovery, pending.backup);
            require(stock::load(recovery).backup == pending.backup, "package_digest_mismatch");
            checkCancellation();
            pending.begin(resume, !resume && !stock::isStock(session.source));
            session.destructive = true;
        }
        // Keep individual commands short and never round an erase into RF_CAL.
        while (length) {
            constexpr size_t block = 64 * 1024;
            const size_t n = std::min(length, block - offset % block);
            require(esp_loader_flash_erase_region(&session.loader, offset, n) == ESP_LOADER_SUCCESS,
                    "erase_failed");
            offset += n;
            length -= n;
        }
        if (first) {
            std::array<unsigned char, stock::sector> boot;
            read(0, boot);
            require(std::ranges::all_of(boot, [](auto byte) { return byte == 0xff; }),
                    "boot_erase_unconfirmed");
        }
    }

    void program(size_t offset, View bytes) override {
        stock::checkChange(offset, bytes.size());
        require(session.destructive, "erase_required");
        esp_loader_flash_cfg_t cfg{};
        cfg.offset = offset;
        cfg.image_size = bytes.size();
        cfg.block_size = 1024;
        require(esp_loader_flash_start(&session.loader, &cfg) == ESP_LOADER_SUCCESS,
                "flash_start_failed");
        for (size_t pos = 0; pos < bytes.size(); pos += cfg.block_size) {
            require(esp_loader_flash_write(&session.loader, &cfg, bytes.data() + pos,
                                           cfg.block_size) == ESP_LOADER_SUCCESS,
                    "flash_write_failed");
        }
        // v2.2.0 verifies this range and keeps the RAM stub running for readback.
        require(esp_loader_flash_finish(&session.loader, &cfg) == ESP_LOADER_SUCCESS,
                "flash_finish_failed");
    }

    void read(size_t offset, Bytes out) override {
        stock::checkRange(offset, out.size());
        require(esp_loader_flash_read(&session.loader, out.data(), offset, out.size()) ==
                    ESP_LOADER_SUCCESS,
                "read_failed");
    }

    stock::ProfileChecksum profileChecksum() override {
        return checksumSector(session.loader, stock::profileStart);
    }

    Json rebootAndHello() override { return session.restart(); }
};
} // namespace

// Discovery does not open a port or create state. Resume still validates the
// marker's ownership and permissions and checks the physical OTP identity.
void listRecovery(Json& result) {
    auto& receipts = result["recoveryByDevice"] = Json::object();
    const auto directory = recoveryDir();
    if (!fs::exists(directory)) return;
    for (const auto& entry : fs::directory_iterator(directory)) {
        const auto name = entry.path().filename().string();
        if (name.size() <= idLength || name[idLength] != '-') continue;
        const auto id = name.substr(0, idLength);
        if (id.find_first_not_of("0123456789abcdef") != id.npos) continue;
        const bool pending = name.ends_with(".pending");
        if (!pending && !name.ends_with(".installed")) continue;
        struct stat st{};
        require(!receipts.contains(id) && lstat(entry.path().c_str(), &st) == 0 &&
                    S_ISDIR(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 0077),
                "unsafe_recovery_state");
        const auto suffix = entry.path().stem().string().substr(idLength);
        receipts[id] = receiptKey(id, suffix);
        result[pending ? "pending" : "recoverable"].push_back(id);
    }
}

static Json programUsb(const fs::path& port, const stock::Images& images, const std::string& id,
                       const fs::path& package, const stock::Images& recovery, bool resume,
                       const Json& profile, std::string_view operation = {}) {
    const auto& original = recovery.backup;
    require(original.device.empty() || original.device == id, "wrong_device");
    const bool upgrade = operation == "upgrade", reinstall = operation == "reinstall";
    const bool install = images.kind == Firmware::Oma;
    require(install ? !resume && (upgrade || reinstall || operation == "install") : operation.empty(),
            "invalid_operation");
    stock::requireStoredRecovery(package, original);
    PendingRestore pending(id, original);
    pending.check(resume);
    // CLI and UI both exercise the full write plan before accessing the port.
    {
        stock::MemoryTarget rehearsal(&recovery);
        if (install) stock::restore(images, rehearsal.id, rehearsal, false, false);
        stock::restore(recovery, rehearsal.id, rehearsal, false, false);
    }
    constexpr unsigned rate = 460800;
    Json result = {{"operation", install ? operation
                                 : resume ? "resume-restore"
                                          : "restore"},
                   {"device", id},
                   {"simulated", false},
                   {"verifiedBytes", flashSize},
                   {"recoveryKey", original.key()},
                   {"firmware", install ? omaVersion : std::string_view(original.version)}};
    emit({{"event", "connecting"}, {"baud", rate}, {"simulated", false}, {"resume", resume}});
    // No speed fallback or automatic retry after any error on this path.
    withSession(port, rate, resume, [&](Session& session) {
        require(session.id == id, "wrong_device");
        if (reinstall)
            require(session.source == Firmware::Oma, "current_required");
        else if (install)
            require(upgrade ? session.source == Firmware::Legacy || session.source == Firmware::VolatileWifi ||
                              session.source == Firmware::SavedWifi || session.source == Firmware::Native ||
                              session.source == Firmware::Remote || session.source == Firmware::Agents ||
                              session.source == Firmware::Direct || session.source == Firmware::Views ||
                              session.source == Firmware::Follow || session.source == Firmware::Unified ||
                              session.source == Firmware::Urgent || session.source == Firmware::Feedback ||
                              session.source == Firmware::Session || session.source == Firmware::Tabs ||
                              session.source == Firmware::Adaptive || session.source == Firmware::Flow ||
                              session.source == Firmware::Facts || session.source == Firmware::Modes ||
                              session.source == Firmware::ModesPatch || session.source == Firmware::Polish ||
                              session.source == Firmware::Fixed || session.source == Firmware::Durable ||
                              session.source == Firmware::Previous
                            : stock::isStock(session.source),
                    upgrade ? "legacy_required" : "stock_required");
        UsbTarget target(session, pending, resume, package, recovery.firmware);
        const bool keepProfile = reinstall || (upgrade && compatibleProfile(session.source));
        stock::restore(images, id, target, keepProfile);
        pending.complete(install);
        if (install) {
            result["applicationSha256"] = omaSha256;
            result["synced"] = syncAfterBoot(session, profile);
        }
    });
    return result;
}

Json restoreUsb(const fs::path& port, const fs::path& package, const std::string& id, bool resume) {
    validateId(id);
    const auto recovery = stock::load(package);
    return programUsb(port, recovery, id, package, recovery, resume, nullptr);
}

#ifdef OMAVIBETV_USB_INSTALL
Json installUsb(const fs::path& port, const fs::path& package, const fs::path& image,
                const std::string& id, const Json& profile, std::string_view operation) {
    validateId(id);
    const auto recovery = stock::load(package);
    const auto custom = stock::loadInstall(recovery, image);
    return programUsb(port, custom, id, package, recovery, false, profile, operation);
}
#endif
} // namespace tv
