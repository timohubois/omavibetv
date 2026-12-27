#include "stock.hpp"
#include "stock_image.hpp"

#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <memory>
#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>

namespace tv::stock {
fs::path recoveryDir() {
    return fs::path(g_get_user_state_dir()) / "omavibetv" / "recovery";
}

// Canonical documents are regenerated on every open. These checks detect
// damage; authorization to write comes only from the TV or its prior receipt.
std::string manifest(const Backup& backup, size_t size) {
    return Json{{"format", 2}, {"board", board}, {"device", backup.device},
                {"firmwareVersion", backup.version}, {"applicationBytes", size},
                {"applicationSha256", backup.application}, {"filesystemSha256", pins.filesystem}}.dump() + "\n";
}

std::string sums(const Backup& backup, const std::string& document) {
    const auto digest = hash({reinterpret_cast<const unsigned char*>(document.data()), document.size()});
    return backup.application + "  firmware.bin\n" + std::string(pins.filesystem) +
           "  littlefs.bin\n" + digest + "  manifest.json\n";
}

namespace {
struct Member {
    std::string_view name;
    size_t size;
    std::vector<unsigned char> data;
};

std::vector<unsigned char> readFile(const fs::path& path) {
    // Limit both the archive and each decoded member. No extraction to disk.
    struct stat st{};
    require(lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode), "package_unavailable");
    struct File {
        int fd;
        ~File() {
            if (fd >= 0)
                close(fd);
        }
    } file{open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    require(file.fd >= 0 && fstat(file.fd, &st) == 0 && S_ISREG(st.st_mode), "package_unavailable");
    require(st.st_size > 0 && st.st_size <= 3 * 1024 * 1024, "package_size");
    std::vector<unsigned char> zip(st.st_size);
    for (size_t pos = 0; pos < zip.size();) {
        auto n = read(file.fd, zip.data() + pos, zip.size() - pos);
        if (n < 0 && errno == EINTR)
            continue;
        require(n > 0, "package_read_failed");
        pos += n;
    }
    return zip;
}
} // namespace

Images load(const fs::path& package) {
    auto zip = readFile(package);
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(),
                                                                  archive_read_free);
    auto* a = reader.get();
    require(a && archive_read_support_format_zip_seekable(a) == ARCHIVE_OK &&
                archive_read_open_memory(a, zip.data(), zip.size()) == ARCHIVE_OK,
            "invalid_package");

    // Bound every allocation before decoding. Check all four members
    // together, independent of archive order, file name or supplied manifest.
    Member entries[] = {{"firmware.bin", 0, {}},
                        {"littlefs.bin", fsEnd - fsStart, {}},
                        {"manifest.json", 0, {}},
                        {"SHA256SUMS", 238, {}}};
    archive_entry* entry = nullptr;
    for (;;) {
        int status = archive_read_next_header(a, &entry);
        if (status == ARCHIVE_EOF)
            break;
        require(status == ARCHIVE_OK && archive_entry_filetype(entry) == AE_IFREG &&
                    !archive_entry_is_encrypted(entry) && !archive_entry_hardlink(entry) &&
                    !archive_entry_symlink(entry) && archive_entry_pathname(entry),
                "invalid_package");
        auto* member = std::ranges::find(entries, std::string_view(archive_entry_pathname(entry)),
                                         &Member::name);
        require(member != std::end(entries) && member->data.empty(), "unexpected_package_entry");
        if (member == entries || member == &entries[2]) {
            const auto length = archive_entry_size(entry);
            require(member == entries ? length > 0x1018 && length <= 1044464
                                      : length > 0 && length <= 1046, "package_entry_size");
            member->size = static_cast<size_t>(length);
        }
        require(archive_entry_size(entry) == static_cast<la_int64_t>(member->size),
                "package_entry_size");
        member->data.resize(member->size);
        unsigned char extra;
        require(archive_read_data(a, member->data.data(), member->size) ==
                        static_cast<la_ssize_t>(member->size) &&
                    archive_read_data(a, &extra, 1) == 0,
                "package_read_failed");
    }
    for (const auto& member : entries)
        require(!member.data.empty(), "incomplete_package");
    require(archive_read_close(a) == ARCHIVE_OK, "invalid_package");
    const auto digest = hash(entries[0].data);
    constexpr auto mismatch = "package_digest_mismatch";
    require(hash(entries[1].data) == pins.filesystem, mismatch);
    // Retain the old exact pins only for reading pre-existing owner archives.
    if (entries[2].size == 1046) {
        for (const auto& app : pins.images) {
            if (app.size != entries[0].size || app.application != digest) continue;
            require(hash(entries[2].data) == app.manifest && hash(entries[3].data) == app.sums, mismatch);
            return {std::move(entries[0].data), std::move(entries[1].data), app.kind,
                    {"", digest, std::string(app.version)}};
        }
        throw Error(mismatch);
    }
    const std::string document(entries[2].data.begin(), entries[2].data.end());
    const auto data = Json::parse(document, nullptr, false);
    require(data.is_object() && data.contains("device") && data.at("device").is_string() &&
                data.contains("firmwareVersion") && data.at("firmwareVersion").is_string(), mismatch);
    const Backup backup{data.at("device").get<std::string>(), digest,
                        data.at("firmwareVersion").get<std::string>()};
    validateId(backup.device);
    require(validVersion(backup.version) && document == manifest(backup, entries[0].size) &&
                std::string(entries[3].data.begin(), entries[3].data.end()) == sums(backup, document), mismatch);
    validateApplication(entries[0].data, backup.version);
    return {std::move(entries[0].data), std::move(entries[1].data), Firmware::StockProbe, backup};
}
Images loadInstall(const Images& recovery, const fs::path& image) {
    auto app = readFile(image);
    require(app.size() == omaSize && hash(app) == omaSha256, "unapproved_image");
    require(isStock(recovery.kind) && recovery.firmware.size() > sector &&
                std::equal(app.begin(), app.begin() + sector, recovery.firmware.begin()),
            "bootloader_mismatch");
    return {std::move(app), {}, Firmware::Oma};
}
} // namespace tv::stock
