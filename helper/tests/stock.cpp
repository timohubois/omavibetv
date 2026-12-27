#include "stock.hpp"

#include <algorithm>
#include <cstdio>

namespace tv {
void emit(Json) {
}
} // namespace tv

using namespace tv;
using namespace tv::stock;

namespace {
class TestTarget : public MemoryTarget {
  public:
    std::string_view fault;
    int changes = 0, boots = 0, calibrationReads = 0;
    bool committed = false;

    TestTarget() {
        for (size_t i = 0; i < 4096; ++i)
            flash[0x3fc000 + i] = static_cast<unsigned char>(i * 3);
    }

    Identity identify() override {
        auto actual = MemoryTarget::identify();
        if (fault == "device")
            actual.id[0] = 'f';
        if (fault == "model")
            actual.model = "not-a-smalltv";
        if (fault == "capacity")
            actual.capacity /= 2;
        return actual;
    }

    void erase(size_t offset, size_t length) override {
        if (changes++ == 0)
            require(!offset && length == 4096, "boot_not_invalidated_first");
        MemoryTarget::erase(offset, length);
        if (fault == "erase" && offset == 4096)
            throw Error("disconnected");
        if (fault == "sdk" && offset == 0x3fd000)
            flash.back() = 0;
    }

    void program(size_t offset, View bytes) override {
        require(!committed, "write_after_bootloader");
        ++changes;
        if (fault == "disconnect" && offset == 0x210000) {
            MemoryTarget::program(offset, bytes.first(4096));
            throw Error("disconnected");
        }
        MemoryTarget::program(offset, bytes);
        if (fault == "filesystem" && offset == 0x200000)
            flash[offset] ^= 1;
        if (fault == "calibration")
            flash[0x3fc000] = 0xff;
        if (!offset) {
            committed = true;
            if (fault == "commit")
                flash[0] ^= 1;
        }
    }

    void read(size_t offset, Bytes out) override {
        MemoryTarget::read(offset, out);
        if (offset == 0x3fc000 && ++calibrationReads == 2 && fault == "unstable")
            out[0] ^= 1;
        if (changes && fault == "read")
            throw Error("read_failed");
    }

    Json rebootAndHello() override {
        ++boots;
        auto hello = MemoryTarget::rebootAndHello();
        if (fault == "hello")
            hello["firmware"] = "9.9.9";
        return hello;
    }

    void checkResult() const {
        // Independent expected bytes: verify all gaps, padding, EEPROM and SDK sectors too.
        require(boots == 1 && committed, "missing_boot");
        for (size_t i = 0; i < flash.size(); ++i) {
            unsigned char expected = 0xff;
            if (i < 481840)
                expected = static_cast<unsigned char>(i);
            if (i >= 0x200000 && i < 0x3fa000)
                expected = 0x39;
            if (i >= 0x3fc000 && i < 0x3fd000)
                expected = static_cast<unsigned char>(i * 3);
            require(flash[i] == expected, "unexpected_flash");
        }
    }
};

void failure(const fs::path& package, std::string_view fault, std::string_view code, bool modified,
             bool committed = false) {
    TestTarget target;
    target.fault = fault;
    try {
        restore(load(package), target.id, target);
        throw Error("unexpected_success");
    } catch (const Error& e) {
        if (code != e.what())
            throw;
    }
    require((target.changes != 0) == modified && target.committed == committed, "unsafe_progress");
    require(target.boots == (fault == "hello" ? 1 : 0), "unexpected_reset");
    if (fault == "disconnect") {
        // Explicit new recovery attempt, same half-written device, no application required.
        target.fault = {};
        restore(load(package), target.id, target);
        target.checkResult();
    }
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 3, "usage");
    const fs::path zip = argv[1];
    failure(argv[2], "", "package_digest_mismatch", false);
    failure(zip, "device", "wrong_device", false);
    failure(zip, "model", "unsupported_board", false);
    failure(zip, "capacity", "unsupported_flash", false);
    failure(zip, "unstable", "calibration_reads_disagree", false);
    failure(zip, "erase", "disconnected", true);
    failure(zip, "disconnect", "disconnected", true);
    failure(zip, "read", "read_failed", true);
    for (auto fault : {"filesystem", "sdk", "calibration"})
        failure(zip, fault, "readback_mismatch", true);
    failure(zip, "commit", "readback_mismatch", true, true);
    failure(zip, "hello", "unexpected_firmware", true, true);
    std::puts("13 injected failures stopped as expected; full recovery after interruption passed");
    return 0;
} catch (const Error& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
