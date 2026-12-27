#pragma once

#include "stock_catalog.hpp"
#include <vector>
#include <array>

namespace tv::stock {
constexpr size_t sector = 4096;
constexpr size_t fsStart = 0x200000;
constexpr size_t fsEnd = 0x3fa000;
constexpr size_t rfStart = flashSize - 4 * sector;
constexpr size_t profileStart = rfStart - sector;
using ProfileChecksum = std::array<unsigned char, 16>;
constexpr size_t sdkStart = rfStart + sector;
constexpr std::string_view board = "esp8266-smalltv-st7789";

struct Images {
    std::vector<unsigned char> firmware, filesystem;
    Firmware kind = Firmware::StockProbe;
    Backup backup{};
};
fs::path recoveryDir();
std::string manifest(const Backup& backup, size_t size);
std::string sums(const Backup& backup, const std::string& document);
fs::path packagePath(const Backup& backup);
Json recoveryKeys();
void requireStoredRecovery(const fs::path& package, const Backup& backup);
Json prepare(const fs::path& port, const std::string& id);
Images load(const fs::path& package);
Images loadInstall(const Images& recovery, const fs::path& image);

struct Identity {
    std::string id;
    std::string model;
    size_t capacity;
};

// One exclusive session. All operations must either complete in full or throw.
// Identification must not depend on booting the application being replaced.
struct Target {
    virtual ~Target() = default;
    virtual Identity identify() = 0;
    virtual void erase(size_t offset, size_t length) = 0;
    virtual void program(size_t offset, View bytes) = 0;
    virtual void read(size_t offset, Bytes out) = 0;
    virtual ProfileChecksum profileChecksum() { throw Error("profile_check_unavailable"); }
    virtual Json rebootAndHello() = 0;
};

void checkRange(size_t offset, size_t size);
void checkChange(size_t offset, size_t size);
void restore(const Images& images, std::string_view expectedId, Target& target,
             bool keepProfile = false, bool report = true);

// Disposable RAM model for the offline rehearsal.
class MemoryTarget : public Target {
  public:
    explicit MemoryTarget(const Images* stock = nullptr) : original(stock) {}
    static constexpr std::string_view id = "0123456789abcdef0123456789abcdef";
    Identity identify() override;
    void erase(size_t offset, size_t length) override;
    void program(size_t offset, View bytes) override;
    void read(size_t offset, Bytes out) override;
    Json rebootAndHello() override;

  protected:
    const Images* original;
    std::vector<unsigned char> flash = std::vector<unsigned char>(flashSize, 0xa5);
};
} // namespace tv::stock
