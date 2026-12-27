#include "remote.h"
#ifdef ARDUINO
#include <Arduino.h>
#endif

namespace tv {
namespace {
constexpr uint32_t lifetime = 120000;
constexpr uint32_t issueInterval = 10000;
} // namespace

Remote::Remote(Random source) : randomWord(source) {
#ifdef ARDUINO
    if (!randomWord)
        randomWord = ESP.random;
#endif
}

void Remote::configure(const Digest &computer, const Digest &phone, Persist persist) {
    desktopSeen(0);
    desktop = computer;
    mobile = phone;
    save = persist;
    preview = false;
    attempts = 0;
    cooling = false;
}

void Remote::clear(State &state) {
    configure({}, {}, nullptr);
    state.views.clearDesktopData();
    cancel(state);
}

void Remote::cancel(State &state) {
    attempts = 0;
    state.views.pairCode = 0;
    state.views.pairDesktop = false;
}

void Remote::tick(State &state, uint32_t ms) {
    now = ms;
    if (computer && now - lastSeen >= 75000) desktopSeen(0);
    if (!computer && state.views.locked()) state.views.clearDesktopData();
    if (webCooling && now - webStarted >= issueInterval) webCooling = false;
    if (temporary != Digest{} && now - webStarted >= (label ? 90000u : 8u * 3600000u))
        endWeb();
    if (now - desktopRequest >= lifetime)
        desktopCooldown = false;
    if (now - issued >= issueInterval)
        cooling = false;
    if (!attempts || now - issued >= lifetime)
        cancel(state);
}

uint32_t Remote::remaining() const {
    return attempts ? (lifetime - (now - issued) + 999) / 1000 : 0;
}

void Remote::desktopSeen(uint32_t peer) {
    if (!peer || peer != computer) {
        endWeb();
        webCooling = false;
    }
    computer = peer;
    lastSeen = now;
}

void Remote::endWeb() {
    temporary = {};
    label = 0;
    sessionPreview = false;
}

void Remote::mint(char *out) {
    for (unsigned i = 0; i < 64; i += 8) {
        uint32_t word = randomWord();
        for (unsigned j = 0; j < 8; ++j, word >>= 4)
            out[i + j] = "0123456789abcdef"[word & 15];
    }
}

int Remote::requestWeb(const State &state, uint32_t peer, char *out) {
    if (!sameComputer(peer) || !randomWord || state.setupKey[0] || state.link != Link::Online)
        return 403;
    if (attempts || webCooling || temporary != Digest{}) return 429;
    mint(out);
    const auto key = digest(out, 64);
    if (key == desktop || key == mobile || key == Digest{}) return 500;
    temporary = key;
    // This label identifies the request to compare; it never authenticates it.
    label = 100000 + randomWord() % 900000;
    webStarted = now;
    webCooling = true;
    return 209;
}

bool Remote::decideWeb(uint32_t peer, uint32_t request, bool approve) {
    if (!sameComputer(peer) || !label || label != request) return false;
    if (!approve) endWeb();
    else {
        label = 0;
        webStarted = now;
        webCooling = false;
    }
    return true;
}

bool Remote::allow(State &state, bool phone) {
    if (cooling || !randomWord || label)
        return false;
    cooling = true;
    issued = now;
    attempts = 5;
    invitingPhone = phone;
    state.views.pairDesktop = !phone;
    state.views.pairCode = 100000 + randomWord() % 900000;
    return true;
}

bool Remote::canRequestDesktop(const State &state) const {
    return save && randomWord && !label && state.link == Link::Online && !state.setupKey[0] && state.views.power && !state.views.locked() &&
           (attempts ? !invitingPhone : !desktopCooldown && !cooling);
}

uint32_t Remote::requestDesktop(State &state) {
    if (!canRequestDesktop(state))
        return 0;
    if (attempts)
        return remaining();
    if (!allow(state, false))
        return 0;
    desktopCooldown = true;
    desktopRequest = now;
    return remaining();
}

bool Remote::replace(bool phone, const Digest &next) {
    Digest &current = phone ? mobile : desktop;
    if (current == next)
        return true;
    // Keep the live credential valid until the replacement has been verified.
    if (save && !save(phone ? desktop : next, phone ? next : mobile))
        return false;
    preview = false;
    current = next;
    return true;
}

int Remote::pair(State &state, uint32_t code, const char *desktopToken, char *phoneToken) {
    const bool phone = !desktopToken;
    if (!attempts || invitingPhone != phone)
        return 403;
    if (!code || code != state.views.pairCode) {
        if (--attempts)
            return 403;
        cancel(state);
        return 429;
    }
    if (phone) mint(phoneToken);
    const Digest next = digest(phone ? phoneToken : desktopToken, 64);
    if (next == verifier(!phone) || next == temporary)
        return 400;
    if (!replace(phone, next))
        return 500;
    if (!phone) {
        desktopSeen(0);
        state.views.clearDesktopData();
    }
    preview = false;
    cancel(state);
    return 200;
}

bool Remote::revoke(State &state, bool phone) {
    if (!replace(phone, {}))
        return false;
    if (!phone) {
        desktopSeen(0);
        state.views.clearDesktopData();
        preview = false;
    }
    cancel(state);
    return true;
}
} // namespace tv
