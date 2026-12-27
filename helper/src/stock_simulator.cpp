#include "stock.hpp"

#include <algorithm>

namespace tv::stock {
Identity MemoryTarget::identify() {
    return {std::string(id), std::string(board), flash.size()};
}

void MemoryTarget::erase(size_t offset, size_t length) {
    checkChange(offset, length);
    std::fill_n(flash.begin() + offset, length, 0xff);
}

void MemoryTarget::program(size_t offset, View bytes) {
    checkChange(offset, bytes.size());
    for (size_t i = 0; i < bytes.size(); ++i) {
        auto& current = flash[offset + i];
        require((current & bytes[i]) == bytes[i], "sector_not_erased");
        current &= bytes[i];
    }
}

void MemoryTarget::read(size_t offset, Bytes out) {
    checkRange(offset, out.size());
    std::copy_n(flash.begin() + offset, out.size(), out.begin());
}

Json MemoryTarget::rebootAndHello() {
    if (hash(View(flash).first(omaSize)) == omaSha256)
        return {{"kind", "hello"},  {"product", "omavibetv"}, {"protocolVersion", 1},
                {"board", board},   {"firmware", omaVersion}, {"clockSet", false},
                {"brightness", 20}, {"freeHeap", 30000}};
    if (original) {
        require(hash(View(flash).first(original->firmware.size())) == original->backup.application,
                "unknown_firmware");
        return {{"kind", "hello"}, {"board", board}, {"firmware", original->backup.version},
                {"capabilities", {{"display", {{"widthPx", 240}, {"heightPx", 240}}}}}};
    }
    for (const auto& app : pins.images) {
        if (hash(View(flash).first(app.size)) != app.application) continue;
        return {{"kind", "hello"}, {"board", board}, {"firmware", app.version},
                {"capabilities", {{"display", {{"widthPx", 240}, {"heightPx", 240}}}}}};
    }
    throw Error("unknown_firmware");
}
} // namespace tv::stock
