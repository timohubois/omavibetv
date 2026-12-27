#include "http.h"
#include "ota.h"
#include "remote.h"
#include <algorithm>
#include <cassert>
#include <fstream>
#include <string>
#include <vector>

namespace {
using namespace tv;
using namespace tv::ota;
using Bytes = std::vector<uint8_t>;
struct Memory {
    Bytes bytes = Bytes(0x400000, 0x55);
    unsigned writes = 0, failAt = 0, corruptAt = 0, failRead = 0, readHit = 1, matchingReads = 0;
    bool read(unsigned address, uint8_t* buf, unsigned size) {
        assert(size <= sector && address + size <= bytes.size());
        if (failRead && address == failRead && ++matchingReads == readHit) return false;
        memcpy(buf, bytes.data() + address, size);
        return true;
    }
    bool replace(unsigned address, const uint8_t* buf) {
        assert(address % sector == 0 && address >= target && address + sector <= source + target);
        if (++writes == failAt) return false;
        memcpy(bytes.data() + address, buf, sector);
        if (writes == corruptAt) bytes[address + 11] ^= 0x80;
        return true;
    }
};

void routes() {
    Http http;
    State state;
    Remote remote;
    const std::string token(64, 'a'), other(64, 'b');
    const auto desktop = digest(token.data(), 64);
    remote.configure(desktop, digest(other.data(), 64), nullptr);
    auto post = [&](std::string path, std::string headers, std::string body = "") {
        http.reset();
        for (auto c : "POST /api/v1/" + path + " HTTP/1.1\r\n" + headers + "\r\n" + body)
            if (int status = http.feed(c, desktop, state, &remote)) return status;
        return 0;
    };
    const auto auth = "Authorization: Bearer " + token + "\r\n";
    const std::string binary = "Content-Type: application/octet-stream\r\nContent-Length: ";
    const auto body = binary + "642944\r\n";
    assert(post("update", body) == 401);
    assert(post("update", "Authorization: Bearer " + other + "\r\n" + body) == 401);
    assert(post("update", auth + "Origin: http://omavibetv.local\r\n" + body) == 400);
    assert(post("update", auth + body + "Transfer-Encoding: chunked\r\n") == 400);
    assert(post("update", auth + body + "Content-Length: 642944\r\n") == 400);
    assert(post("update", auth + binary + "1044593\r\n") == 413);
    assert(post("update", auth + binary + "140\r\n") == 400);
    assert(post("update", auth + body) == 214 && http.uploadSize() == 642944);
    const std::string browser = "Host: omavibetv.local\r\nOrigin: http://omavibetv.local\r\nX-OmaVibeTV: 1\r\nCookie: omavibetv=" + other + "\r\n";
    auto json = [&](bool web, std::string op) {
        const auto text = "{\"kind\":\"request\",\"op\":\"" + op + "\"}";
        return post(web ? "remote" : "control", (web ? browser : auth) + "Content-Type: application/json\r\nContent-Length: " + std::to_string(text.size()) + "\r\n", text);
    };
    auto wifi = [&](bool web, const std::string& op, const std::string& confirm) {
        const auto text = "{\"kind\":\"request\",\"op\":\"" + op + "\",\"confirmed\":" + confirm + "}";
        return post(web ? "remote" : "control", (web ? browser : auth) +
                    "Content-Type: application/json\r\nContent-Length: " + std::to_string(text.size()) + "\r\n", text);
    };
    for (auto op : {"wifiOff", "forgetNetwork"}) {
        assert(json(false, op) == 403 && wifi(true, op, "true") == 403);
        assert(wifi(false, op, "false") == 403 && wifi(false, op, "1") == 403);
        assert(wifi(false, op, "true") == (std::string(op) == "wifiOff" ? 215 : 216));
    }
    assert(json(true, "otaCode") == 403 && json(false, "otaCode") == 213);
    remote.preview = true;
    assert(json(true, "preview") == 207);
    state.otaKey[0] = 'A';
    assert(json(true, "preview") == 403);
    assert(wifi(false, "forgetNetwork", "true") == 403 && wifi(false, "wifiOff", "true") == 403);
    assert(json(true, "otaCancel") == 403 && state.otaKey[0]);
    assert(json(false, "otaCancel") == 200 && !state.otaKey[0]);
    state.ota.phase = OtaPhase::Staging;
    assert(json(true, "preview") == 403 && wifi(false, "wifiOff", "true") == 403);
}

void redraws() {
    ProgressRefresh refresh;
    OtaProgress displayed;
    constexpr uint32_t start = UINT32_MAX - 100;
    assert(refresh.update(displayed, start, OtaPhase::Preparing));
    assert(refresh.update(displayed, start, OtaPhase::Staging, 0, 1000));
    assert(!refresh.update(displayed, start + 149, OtaPhase::Staging, 251, 1000));
    assert(displayed.percent == 0);
    assert(refresh.update(displayed, start + 150, OtaPhase::Staging, 251, 1000));
    assert(displayed.percent == 25);
    assert(!refresh.update(displayed, start + 301, OtaPhase::Staging, 259, 1000));
    assert(refresh.update(displayed, start + 301, OtaPhase::VerifyStaged, 259, 1000));
    assert(refresh.update(displayed, start + 302, OtaPhase::FinalVerify, 1000, 1000));
    assert(displayed.percent == 99);
    assert(refresh.update(displayed, start + 303, OtaPhase::Rebooting));
    assert(displayed.phase == OtaPhase::Rebooting && displayed.percent == 100);
}
} // namespace

int main() {
    routes();
    redraws();
    std::ifstream input("../../firmware/.pio/build/smalltv/firmware.bin", std::ios::binary);
    Bytes image((std::istreambuf_iterator<char>(input)), {});
    assert(image.size() > sector + 24 && imageSize(image.data() + sector) == image.size());
    Bytes current = image;
    current.resize(current.size() - 16); // The installed and incoming releases need not be equal sizes.
    const uint32_t currentSize = current.size();
    memcpy(current.data() + sector + 16, &currentSize, sizeof(currentSize));
    Memory memory;
    std::copy(current.begin(), current.end(), memory.bytes.begin());
    State state;
    Approval code(state);
    const auto random = []() -> uint32_t { return 7; };
    constexpr uint32_t start = 0xffffff00;
    char running[65];
    hex(digest(current.data(), current.size()), running);
    auto packet = [&](const Bytes& app) {
        char head[129];
        hex(digest(app.data(), app.size()), head);
        Digest mac{};
        const auto transition = std::string(running) + head;
        HMAC(EVP_sha256(), code.key, 20, reinterpret_cast<const uint8_t*>(transition.data()), transition.size(), mac.data(), nullptr);
        hex(mac, head + 64);
        Bytes result(head, head + 128);
        result.insert(result.end(), app.begin(), app.end());
        return result;
    };
    code.issue(start, random);
    auto request = packet(image);
    struct Report { OtaPhase phase; unsigned done, total; };
    std::vector<Report> reports;
    auto attempt = [&](const Bytes& bytes, unsigned cut = 0, unsigned age = 1000, unsigned delay = 0) {
        unsigned pos = 0;
        reports.clear();
        memory.matchingReads = 0;
        auto receive = [&](uint8_t *buf, unsigned n) {
            if (pos + n > bytes.size() - cut) return false;
            memcpy(buf, bytes.data() + pos, n);
            pos += n;
            if (pos == prefix) age += delay;
            return true;
        };
        uint8_t buf[sector];
        return stage(memory, receive, bytes.size(), code, [&] { return start + age; }, current.size(), running, buf,
                     [&](OtaPhase phase, unsigned done, unsigned total) { reports.push_back({phase, done, total}); });
    };
    assert(!attempt(request, 0, 180000) && reports.empty());
    assert(!attempt(request, 0, 179999, 1) && !memory.writes);
    code.issue(start, random);
    running[0] ^= 1;
    assert(!attempt(request) && !memory.writes);
    running[0] ^= 1;
    code.issue(start, random);
    request[65] ^= 1;
    assert(!attempt(request));
    request[65] ^= 1;
    assert(!attempt(request) && !memory.writes);
    code.issue(start, random);
    assert(!attempt(packet(current)) && !memory.writes);
    for (unsigned index : {0u, sector, sector + 16}) {
        image[index] ^= 1;
        code.issue(start, random);
        assert(!attempt(packet(image)));
        image[index] ^= 1;
    }
    code.issue(start, random);
    assert(!attempt(request, 1));
    assert(reports.back().phase == OtaPhase::Staging && reports.back().done < image.size());
    request.back() ^= 1;
    code.issue(start, random);
    assert(!attempt(request));
    assert(reports.back().phase == OtaPhase::VerifyStaged && reports.back().done == 2 * image.size());
    request.back() ^= 1;
    const unsigned sectors = (image.size() + sector - 1) / sector;
    const unsigned sourceSectors = (currentSize + sector - 1) / sector;
    for (unsigned n : {1u, sectors, sectors + 1, sectors + sourceSectors}) {
        code.issue(start, random);
        memory.failAt = memory.writes + n;
        assert(!attempt(request));
        if (n == 1) assert(reports.size() == 1 && reports.back().done == 0);
        if (n == sectors + 1)
            assert(reports.back().phase == OtaPhase::Snapshot && reports.back().done == 2 * image.size());
        code.issue(start, random);
        memory.corruptAt = memory.writes + n;
        assert(!attempt(request));
    }
    for (unsigned address : {sector, target, source}) {
        code.issue(start, random);
        memory.failRead = address;
        assert(!attempt(request));
    }
    memory.failRead = target;
    memory.readHit = 2; // The staged image passed its first readback but fails the final one.
    code.issue(start, random);
    assert(!attempt(request));
    assert(reports.back().phase == OtaPhase::FinalVerify && reports.back().done == 2 * (image.size() + currentSize));
    memory.failRead = 0;
    code.issue(start, random);
    assert(attempt(request));
    unsigned done = 0, at = 0;
    const unsigned total = 3 * image.size() + 2 * currentSize;
    auto expect = [&](OtaPhase phase, unsigned size, bool first = true) {
        auto check = [&] {
            assert(at < reports.size());
            const auto& entry = reports[at++];
            assert(entry.phase == phase && entry.done == done && entry.total == total);
        };
        if (first) check();
        for (unsigned offset = 0; offset < size; offset += sector) {
            done += std::min(sector, size - offset);
            check();
        }
    };
    expect(OtaPhase::Staging, image.size());
    expect(OtaPhase::VerifyStaged, image.size());
    expect(OtaPhase::Snapshot, currentSize);
    expect(OtaPhase::FinalVerify, currentSize);
    expect(OtaPhase::FinalVerify, image.size(), false);
    assert(at == reports.size() && done == total);
    assert(!attempt(request) && reports.empty());
    assert(!memcmp(memory.bytes.data(), current.data(), current.size()));
    assert(!memcmp(memory.bytes.data() + target, image.data(), image.size()));
    assert(!memcmp(memory.bytes.data() + source, current.data(), current.size()));
    for (unsigned i = source + sourceSectors * sector; i < memory.bytes.size(); ++i) assert(memory.bytes[i] == 0x55);
    puts("PASS: desktop-only OTA, physical approval, replay/expiry, byte progress, readback faults and image isolation");
}
