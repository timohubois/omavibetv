#pragma once
#include "display.h"

namespace tv {
// A fresh Display emits full-width bands in ascending order. Fill the gaps
// from clear(), never from TFT memory (which may still contain a code).
class Preview final : public Panel {
  public:
    using Write = bool (*)(const uint8_t*, size_t);
    Preview(char* buffer, size_t capacity, Write write)
        : data(reinterpret_cast<uint8_t*>(buffer)), capacity(capacity), write(write) {}

    bool finish() {
        blankTo(side);
        return ok && y == side && (!used || write(data, used));
    }
    void clear(uint16_t color) override { background = color; }
    void beginBand(int top, int) override { blankTo(top); }
    void endBand() override {}
    void row(const uint16_t* pixels) override {
        if (++y > side) ok = false;
        for (int x = 0; ok && x < side;) {
            int start = x++;
            while (x < side && pixels[x] == pixels[start]) ++x;
            run(x - start, pixels[start]);
        }
    }

  private:
    uint8_t* data;
    size_t capacity, used = 0;
    Write write;
    bool ok = true;
    int y = 0;
    uint16_t background = 0;
    void blankTo(int top) {
        if (top < y || top > side) ok = false;
        while (ok && y < top) {
            run(side, background);
            ++y;
        }
    }
    void run(uint8_t n, uint16_t color) {
        if (capacity - used < 3) {
            if (!used || !write(data, used)) {
                ok = false;
                return;
            }
            used = 0;
        }
        data[used++] = n;
        data[used++] = color >> 8;
        data[used++] = color;
    }
};
} // namespace tv
