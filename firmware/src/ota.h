#pragma once
#include "usb.h"
#include <cstring>
#ifdef ARDUINO
#include <Arduino.h>
#include <Crypto.h>
#include <bearssl/bearssl_hash.h>
#else
#include <openssl/hmac.h>
#endif

namespace tv::ota {
// No filesystem is mounted on OmaVibeTV. Keep two independently identifiable
// images for USB recovery if eboot loses power midway through its forward copy.
constexpr unsigned sector = 4096, target = 0x100000, source = 0x200000;
constexpr unsigned limit = 1044464, prefix = 128;
static_assert(limit < target && source + limit < 0x3fa000);

// Draw stage changes immediately, but coalesce progress from consecutive sectors.
struct ProgressRefresh {
    uint32_t lastDraw = 0;

    bool update(OtaProgress& shown, uint32_t now, OtaPhase phase, unsigned done = 0, unsigned total = 1) {
        // Bounded by five image passes. Reserve 100% for a confirmed reboot command.
        const unsigned measured = done * 100 / total;
        const unsigned percent = phase == OtaPhase::Rebooting ? 100 : measured < 100 ? measured : 99;
        if (phase == shown.phase && (percent == shown.percent || now - lastDraw < 150)) return false;
        shown = {phase, uint8_t(percent)};
        lastDraw = now;
        return true;
    }
};

inline void hex(const Digest& bytes, char *out) {
    constexpr char digits[] = "0123456789abcdef";
    for (auto b : bytes) {
        *out++ = digits[b >> 4];
        *out++ = digits[b & 15];
    }
    *out = 0;
}

// The bearer is sent over HTTP and cannot authenticate executable code on
// its own. This independent 100-bit key goes only to the physical panel.
struct Approval {
    char (&key)[21];
    uint32_t &issued;
    explicit Approval(State& state) : key(state.otaKey), issued(state.otaIssued) {}
    void issue(uint32_t now, uint32_t (*randomWord)()) {
        issued = now;
        for (unsigned i = 0; i < 20; ++i)
            key[i] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"[randomWord() & 31];
    }
    void clear() { memset(key, 0, sizeof(key)); }
    bool active(uint32_t now) const { return *key && now - issued < 180000; }
    bool consume(uint32_t now, const char *header, const char *runningHash) {
        char transition[128];
        memcpy(transition, runningHash, 64);
        memcpy(transition + 64, header, 64);
        const bool valid = active(now);
        Digest mac{};
#ifdef ARDUINO
        experimental::crypto::SHA256::hmac(transition, sizeof(transition), key, 20, mac.data(), mac.size());
#else
        HMAC(EVP_sha256(), key, 20, reinterpret_cast<const unsigned char*>(transition), sizeof(transition), mac.data(), nullptr);
#endif
        clear();
        char expected[65];
        hex(mac, expected);
        unsigned diff = 0;
        for (unsigned i = 0; i < 64; ++i) diff |= expected[i] ^ header[64 + i];
        return valid && !diff;
    }
};

inline unsigned imageSize(const uint8_t *header) {
    if (memcmp(header, "\xe9\x05\x02\x40", 4)) return 0;
    uint32_t size;
    memcpy(&size, header + 16, sizeof(size));
    return size >= 0x1018 && size <= limit && !(size % 16) ? size : 0;
}

// Flash and stream adapters share this exact bounded write plan with host tests.
// A single scratch sector is reused, never allocated on the ESP's small stack.
struct Unreported { void operator()(unsigned) const {} };

template<class Flash, class Readback = Unreported>
bool fingerprint(Flash& flash, unsigned start, unsigned size, uint8_t* buf, char *out, Readback readback = {}) {
#ifdef ARDUINO
    br_sha256_context ctx;
    br_sha256_init(&ctx);
#else
    auto *ctx = EVP_MD_CTX_new();
    if (!ctx || !EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr)) abort();
#endif
    bool ok = true;
    for (unsigned offset = 0; offset < size; offset += sector) {
        unsigned n = size - offset < sector ? size - offset : sector;
        if (!flash.read(start + offset, buf, n)) { ok = false; break; }
#ifdef ARDUINO
        br_sha256_update(&ctx, buf, n);
        yield();
#else
        if (!EVP_DigestUpdate(ctx, buf, n)) abort();
#endif
        readback(n);
    }
    Digest result{};
#ifdef ARDUINO
    br_sha256_out(&ctx, result.data());
#else
    if (!EVP_DigestFinal_ex(ctx, result.data(), nullptr)) abort();
    EVP_MD_CTX_free(ctx);
#endif
    if (ok) hex(result, out);
    return ok;
}

template<class Flash, class Receive, class Clock, class Report>
bool stage(Flash& flash, Receive receive, unsigned length, Approval& code, Clock now,
           unsigned runningSize, const char *runningHash, uint8_t *buf, Report report) {
    char header[prefix], check[65];
    if (length < prefix + 0x1018 || length > prefix + limit || length % 16 ||
        !runningSize || runningSize > limit || !code.active(now()) ||
        !receive(reinterpret_cast<uint8_t*>(header), prefix) || !code.consume(now(), header, runningHash) ||
        !memcmp(header, runningHash, 64)) return false;
    const unsigned size = length - prefix;
    // Stage and read back the new image, save the old image, then verify both.
    const unsigned total = 3 * size + 2 * runningSize;
    unsigned done = 0;
    auto phase = OtaPhase::Staging;
    auto advance = [&](unsigned n) { report(phase, done += n, total); };
    advance(0);
    if (!flash.read(0, buf, sector)) return false;
    const auto boot = digest(buf, sector);
    for (unsigned offset = 0; offset < size; offset += sector) {
        unsigned n = size - offset < sector ? size - offset : sector;
        if (!receive(buf, n) || (!offset && digest(buf, sector) != boot) ||
            (offset == sector && imageSize(buf) != size)) return false;
        memset(buf + n, 0xff, sector - n);
        if (!flash.replace(target + offset, buf)) return false;
        advance(n);
    }
    phase = OtaPhase::VerifyStaged;
    advance(0);
    if (!fingerprint(flash, target, size, buf, check, advance) || memcmp(check, header, 64)) return false;
    phase = OtaPhase::Snapshot;
    advance(0);
    for (unsigned offset = 0; offset < runningSize; offset += sector) {
        unsigned n = runningSize - offset < sector ? runningSize - offset : sector;
        if (!flash.read(offset, buf, n)) return false;
        memset(buf + n, 0xff, sector - n);
        if (!flash.replace(source + offset, buf)) return false;
        advance(n);
    }
    phase = OtaPhase::FinalVerify;
    advance(0);
    return fingerprint(flash, source, runningSize, buf, check, advance) && !strcmp(check, runningHash) &&
           fingerprint(flash, target, size, buf, check, advance) && !memcmp(check, header, 64);
}
} // namespace tv::ota
