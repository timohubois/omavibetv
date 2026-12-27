#pragma once
#include "usb.h"

namespace tv {
// One short-lived invitation at a time; accepting it replaces only that client.
class Remote {
  public:
    using Persist = bool (*)(const Digest &desktop, const Digest &phone);
    using Random = uint32_t (*)();
    explicit Remote(Random source = nullptr);
    void configure(const Digest &desktop, const Digest &phone, Persist persist);
    void clear(State &state);
    // A temporary browser gets its own verifier and grant, never a saved slot.
    void desktopSeen(uint32_t peer);
    bool sameComputer(uint32_t peer) const { return peer && peer == computer && paired(false); }
    int requestWeb(const State &state, uint32_t peer, char *out);
    bool decideWeb(uint32_t peer, uint32_t request, bool approve);
    void endWeb();
    uint32_t webRequest() const { return label; }
    bool webSession() const { return !label && temporary != Digest{}; }
    const Digest &webVerifier() const { return temporary; }
    bool sessionPreview = false;
    bool preview = false; // Desktop grant for this browser pairing and boot only.
    void tick(State &state, uint32_t now);
    bool allow(State &state, bool phone);
    // A LAN request can ask for a physical code, never read it or
    // displace an open invitation. Returns zero while unavailable.
    bool canRequestDesktop(const State &state) const;
    uint32_t requestDesktop(State &state);
    void cancel(State &state);
    uint32_t remaining() const;
    const Digest &verifier(bool phone) const { return phone ? mobile : desktop; }
    bool paired(bool phone) const { return verifier(phone) != Digest{}; }

    // HTTP status. For a phone, desktopToken is null and the 64 hex digits
    // are minted directly into the caller's outgoing cookie, never stored here.
    int pair(State &state, uint32_t code, const char *desktopToken, char *phoneToken);
    bool revoke(State &state, bool phone);

  private:
    Random randomWord;
    Persist save = nullptr;
    Digest desktop{}, mobile{}, temporary{};
    uint32_t computer = 0, lastSeen = 0, label = 0, webStarted = 0;
    bool webCooling = false;
    void mint(char *out);
    uint32_t now = 0, issued = 0;
    uint8_t attempts = 0;
    bool invitingPhone = false, cooling = false;
    bool desktopCooldown = false;
    uint32_t desktopRequest = 0;

    bool replace(bool phone, const Digest &next);
};
} // namespace tv
