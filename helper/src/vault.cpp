#include "vault.hpp"

#include <arpa/inet.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <glib.h>
#include "private_pipe.hpp"
#include <memory>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <systemd/sd-id128.h>
#include <unistd.h>

namespace tv {
namespace {
constexpr auto unavailable = "vault_unavailable";
constexpr auto filename = "connection.enc";

struct Pair {
    char device[idLength + 1]{}, ip[INET_ADDRSTRLEN]{}, token[65]{};
    ~Pair() { OPENSSL_cleanse(token, sizeof token); }

    void validate() const {
        require(!device[idLength] && !ip[sizeof ip - 1] && !token[64], unavailable);
        validateId(device);
        in_addr address{};
        require(inet_pton(AF_INET, ip, &address) == 1, "invalid_address");
        const auto n = ntohl(address.s_addr);
        require((n >> 24) == 10 || (n >> 20) == 0xac1 || (n >> 16) == 0xc0a8, "invalid_address");
        const std::string_view value(token, 64);
        require(value.find_first_not_of("0123456789abcdef") == value.npos, "private_pipe_required");
    }

    void readFromPipe(const char* id, const char* address) {
        privatePipe(STDIN_FILENO);
        validateId(id);
        require(strlen(address) < sizeof ip, "invalid_address");
        strcpy(device, id);
        strcpy(ip, address);
        require(fread(token, 1, sizeof token, stdin) == sizeof token && token[64] == '\n' &&
                    fgetc(stdin) == EOF && feof(stdin), "private_pipe_required");
        token[64] = 0;
        validate();
    }
};

// Fixed-size v1 envelope. Only this encrypted representation goes to disk.
struct Record {
    unsigned char version = 1, salt[16]{}, nonce[12]{}, ciphertext[sizeof(Pair)]{}, tag[16]{};
};
static_assert(sizeof(Pair) == 114 && sizeof(Record) == 159);

// This binds a copied file to an installation and UID, not to a secret known
// only to the user. Local software can derive the same key. Never send or
// persist the machine identifier, its application-specific value or the key.
bool machine(sd_id128_t& id) {
    const auto app = SD_ID128_MAKE(9a,4b,21,da,73,4a,4b,39,9f,11,82,a6,8c,07,6e,35);
    return sd_id128_get_machine_app_specific(app, &id) >= 0 && !sd_id128_is_null(id);
}

void cryptPair(Record& record, Pair& pair, bool encrypt) {
    require(record.version == 1, unavailable);
    if (encrypt)
        require(RAND_bytes(record.salt, sizeof record.salt) == 1 &&
                RAND_bytes(record.nonce, sizeof record.nonce) == 1, unavailable);

    sd_id128_t id{};
    require(machine(id), unavailable);
    const auto info = "omavibetv/connection/v1/" + std::to_string(getuid());
    std::array<unsigned char, 32> key{};
    size_t size = key.size();
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> kdf(
        EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr), EVP_PKEY_CTX_free);
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(
        EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    const bool ready = kdf && ctx && EVP_PKEY_derive_init(kdf.get()) > 0 &&
        EVP_PKEY_CTX_set_hkdf_md(kdf.get(), EVP_sha256()) > 0 &&
        EVP_PKEY_CTX_set1_hkdf_key(kdf.get(), id.bytes, sizeof id.bytes) > 0 &&
        EVP_PKEY_CTX_set1_hkdf_salt(kdf.get(), record.salt, sizeof record.salt) > 0 &&
        EVP_PKEY_CTX_add1_hkdf_info(kdf.get(), reinterpret_cast<const unsigned char*>(info.data()), info.size()) > 0 &&
        EVP_PKEY_derive(kdf.get(), key.data(), &size) > 0 && size == key.size() &&
        EVP_CipherInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.data(), record.nonce, encrypt) == 1;
    OPENSSL_cleanse(&id, sizeof id);
    OPENSSL_cleanse(key.data(), key.size());
    require(ready, unavailable);

    auto* plain = reinterpret_cast<unsigned char*>(&pair);
    int n = 0;
    unsigned char final[EVP_MAX_BLOCK_LENGTH];
    if (!encrypt)
        require(EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, sizeof record.tag, record.tag) == 1, unavailable);
    require(EVP_CipherUpdate(ctx.get(), encrypt ? record.ciphertext : plain, &n,
                             encrypt ? plain : record.ciphertext, sizeof pair) == 1 && n == sizeof pair &&
            EVP_CipherFinal_ex(ctx.get(), final, &n) == 1 && n == 0, unavailable);
    if (encrypt)
        require(EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, sizeof record.tag, record.tag) == 1, unavailable);
}

struct Fd {
    int fd;
    ~Fd() { if (fd >= 0) close(fd); }
};

bool privateFile(const struct stat& st) {
    return S_ISREG(st.st_mode) && st.st_uid == getuid() && st.st_nlink == 1 && !(st.st_mode & 0077);
}
} // namespace

Json vault(std::span<char*> args) {
    require(!args.empty(), "usage");
    const std::string_view op(args[0]);
    const bool save = op == "remember";
    Pair pair;
    if (save) {
        require(args.size() == 4 && std::string_view(args[3]) == "--confirm-save", "confirmation_required");
        pair.readFromPipe(args[1], args[2]);
    } else {
        require(args.size() == 1 && (op == "vault-status" || op == "recall" || op == "forget-token"), "usage");
        if (op == "recall") privatePipe(STDOUT_FILENO);
    }

    const auto dir = fs::path(g_get_user_state_dir()) / "omavibetv";
    require(dir.is_absolute(), unavailable);
    if (save) require(g_mkdir_with_parents(dir.c_str(), 0700) == 0, unavailable);
    Fd root{open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)};
    bool saved = false;
    if (root.fd < 0) {
        require(errno == ENOENT && !save, unavailable);
    } else {
        struct stat st{};
        require(!fstat(root.fd, &st) && st.st_uid == getuid() && !(st.st_mode & 0077) &&
                !flock(root.fd, LOCK_EX | LOCK_NB), unavailable);
        saved = !fstatat(root.fd, filename, &st, AT_SYMLINK_NOFOLLOW);
        require(saved ? privateFile(st) : errno == ENOENT, unavailable);
    }
    if (op == "vault-status") {
        // Metadata only: no directory creation or credential reads.
        auto parent = dir;
        while (parent != parent.root_path() && access(parent.c_str(), F_OK) < 0 && errno == ENOENT)
            parent = parent.parent_path();
        sd_id128_t id{};
        const bool available = !access(parent.c_str(), W_OK | X_OK) && machine(id);
        return {{"available", available}, {"saved", saved}};
    }
    if (op == "forget-token") {
        require(!saved || !unlinkat(root.fd, filename, 0), unavailable);
        return Json::object();
    }
    Record record;
    if (save) {
        cryptPair(record, pair, true);
        // Pin the private parent while GLib atomically replaces the ciphertext.
        const auto path = "/proc/self/fd/" + std::to_string(root.fd) + "/" + filename;
        const auto flags = GFileSetContentsFlags(G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE);
        require(g_file_set_contents_full(path.c_str(), reinterpret_cast<const char*>(&record),
                                         sizeof record, flags, 0600, nullptr), unavailable);
        return {{"device", pair.device}};
    }
    require(saved, "no_token");
    Fd file{openat(root.fd, filename, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)};
    struct stat st{};
    require(file.fd >= 0 && !fstat(file.fd, &st) && privateFile(st) && st.st_size == sizeof record &&
            read(file.fd, &record, sizeof record) == sizeof record, unavailable);
    cryptPair(record, pair, false);
    pair.validate();
    return {{"device", pair.device}, {"ip", pair.ip}, {"brightness", 50}, {"token", pair.token}};
}
} // namespace tv
