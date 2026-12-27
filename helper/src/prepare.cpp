#include "stock_extract.hpp"
#include "stock_layout.hpp"
#include "usb.hpp"

#include <algorithm>
#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <glib.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace tv::stock {
namespace {
constexpr auto unsafe = "unsafe_recovery_state";
constexpr auto failed = "recovery_write_failed";
constexpr auto assets = "stock_assets_unavailable";

struct Fd {
    int fd;
    ~Fd() { if (fd >= 0) close(fd); }
};

// Device-specific receipts are separate and never created by preparation.
void checkDirectories(bool create) {
    const auto dir = recoveryDir();
    require(dir.is_absolute(), unsafe);
    for (const auto& path : {dir.parent_path(), dir}) {
        if (create)
            require(g_mkdir_with_parents(path.c_str(), 0700) == 0, failed);
        struct stat st{};
        require(lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode) &&
                    st.st_uid == geteuid() && !(st.st_mode & 0077), unsafe);
    }
}

void syncDirectory(const fs::path& path) {
    Fd dir{open(path.c_str(), O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
    require(dir.fd >= 0 && fsync(dir.fd) == 0, failed);
}

void checkStored(const fs::path& path) {
    struct stat st{};
    require(lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
                st.st_nlink == 1 && !(st.st_mode & 0077), unsafe);
}

// A supplied, exactly pinned theme is an alternative to probing asset ranges.
// Never parse a directory listing, arbitrary user JSON or an on-device filesystem.
bool suppliedTheme(Originals& out) {
    const auto path = recoveryDir() / "mini-classic.json";
    Fd file{open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK)};
    if (file.fd < 0 && errno == ENOENT) return false;
    struct stat st{};
    require(file.fd >= 0 && !fstat(file.fd, &st) && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
                st.st_uid == geteuid() && st.st_size == 28710, assets);
    std::vector<unsigned char> data(st.st_size);
    require(read(file.fd, data.data(), data.size()) == static_cast<ssize_t>(data.size()) &&
                hash(data) == "efd9f0e20ada7834e43e2df23601e8b3f378a62d24f94d8d6c9e1fd02ea7a5c8", assets);
    const auto pack = nlohmann::ordered_json::parse(data);
    const auto spec = pack.at("spec").dump() + "\n";
    out.spec.assign(spec.begin(), spec.end());
    const auto encoded = pack.at("assets").at("/themes/mini/mini.gif").at("data").get<std::string>();
    gsize size = 0;
    std::unique_ptr<guchar, decltype(&g_free)> gif(g_base64_decode(encoded.c_str(), &size), g_free);
    require(gif && size == 20870, assets);
    out.gif.assign(gif.get(), gif.get() + size);
    return true;
}

void writeZip(int fd, const Originals& source, const Backup& backup) {
    // Verify the exact clean filesystem before writing even a temporary file payload.
    const auto filesystem = layout::assemble(source.spec, source.gif);
    const auto document = manifest(backup, source.firmware.size());
    std::unique_ptr<archive, decltype(&archive_write_free)> writer(archive_write_new(), archive_write_free);
    auto* zip = writer.get();
    require(zip && archive_write_set_format_zip(zip) == ARCHIVE_OK &&
                archive_write_set_bytes_per_block(zip, 0) == ARCHIVE_OK &&
                archive_write_open_fd(zip, fd) == ARCHIVE_OK, failed);
    auto add = [zip](const char* name, const auto& content) {
        std::unique_ptr<archive_entry, decltype(&archive_entry_free)> entry(archive_entry_new(), archive_entry_free);
        require(entry != nullptr, failed);
        archive_entry_set_pathname(entry.get(), name);
        archive_entry_set_filetype(entry.get(), AE_IFREG);
        archive_entry_set_perm(entry.get(), 0600);
        archive_entry_set_size(entry.get(), content.size());
        require(archive_write_header(zip, entry.get()) == ARCHIVE_OK &&
                    archive_write_data(zip, content.data(), content.size()) == static_cast<la_ssize_t>(content.size()) &&
                    archive_write_finish_entry(zip) == ARCHIVE_OK, failed);
    };
    add("firmware.bin", source.firmware);
    add("littlefs.bin", filesystem);
    add("manifest.json", document);
    add("SHA256SUMS", sums(backup, document));
    require(archive_write_close(zip) == ARCHIVE_OK, failed);
}

void store(const Originals& source, const Backup& backup) {
    const auto dir = recoveryDir();
    auto temp = (dir / ".stock-XXXXXX").string();
    Fd file{g_mkstemp_full(temp.data(), O_RDWR | O_CLOEXEC, 0600)};
    require(file.fd >= 0, failed);
    try {
        writeZip(file.fd, source, backup);
        require(fsync(file.fd) == 0, failed);
        // Reopen using exactly the same four-member verifier as the USB writer.
        checkStored(temp);
        require(load(temp).backup == backup, "package_digest_mismatch");
        require(renameat2(AT_FDCWD, temp.c_str(), AT_FDCWD, packagePath(backup).c_str(),
                          RENAME_NOREPLACE) == 0, failed);
    } catch (...) {
        unlink(temp.c_str());
        throw;
    }
    requireStoredRecovery(packagePath(backup), backup);
}
} // namespace

fs::path packagePath(const Backup& backup) {
    return recoveryDir() / ("omavibetv-stock-" + backup.key() + ".zip");
}

void requireStoredRecovery(const fs::path& package, const Backup& backup) {
    checkDirectories(false);
    const auto dir = recoveryDir();
    require(package == packagePath(backup), "package_unavailable");
    checkStored(package);
    Fd file{open(package.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    require(file.fd >= 0 && fsync(file.fd) == 0, failed);
    syncDirectory(dir);
    syncDirectory(dir.parent_path());
    syncDirectory(dir.parent_path().parent_path());
}

Json recoveryKeys() {
    Json keys = Json::array();
    if (!fs::exists(recoveryDir())) return keys;
    checkDirectories(false);
    for (const auto& entry : fs::directory_iterator(recoveryDir())) {
        const auto& file = entry.path();
        if (!file.filename().string().starts_with("omavibetv-stock-") || file.extension() != ".zip")
            continue;
        try {
            checkStored(file);
            const auto backup = load(file).backup;
            if (file == packagePath(backup)) keys.push_back(backup.key());
        } catch (const Error&) {
            // Damage to another TV's archive must not hide a valid backup.
        }
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

Json prepare(const fs::path& port, const std::string& id) {
    validateId(id);
    checkDirectories(true);
    Originals theme, source;
    bool existing = false, supplied = false;
    Backup backup;
    withSession(port, 460800, false, [&](Session& session) {
        require(session.id == id, "wrong_device");
        source.firmware = readApplication(session, true);
        backup = {id, hash(source.firmware), session.stockVersion};
        const auto package = packagePath(backup);
        struct stat st{};
        existing = lstat(package.c_str(), &st) == 0;
        require(existing || errno == ENOENT, unsafe);
        supplied = !existing && suppliedTheme(theme);
        if (!existing && !supplied) extractAssets(session, source);
        validateBoard(session.restart(), Firmware::StockProbe);
    });
    if (existing) {
        const auto package = packagePath(backup);
        try {
            checkStored(package);
            require(load(package).backup == backup, "recovery_exists_invalid");
        } catch (const Error&) {
            throw Error("recovery_exists_invalid");
        }
        requireStoredRecovery(package, backup);
    } else {
        if (supplied) {
            source.spec = std::move(theme.spec);
            source.gif = std::move(theme.gif);
        }
        store(source, backup);
    }
    return {{"operation", "prepare"}, {"device", id}, {"firmware", backup.version},
            {"recoveryKey", backup.key()},
            {"recoveryReady", true}};
}
} // namespace tv::stock
