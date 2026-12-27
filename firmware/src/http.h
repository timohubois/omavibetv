#pragma once
#include "usb.h"

namespace tv {
class Remote;

// Single connection, single request, no chunking or keep-alive. The transport
// supplies a deadline; this parser never waits or allocates on the heap.
class Http {
  public:
    int feed(char c, const Digest &verifier, State &state, Remote *remote = nullptr);
    void reset(uint32_t address = 0);
    bool session() const { return temporary; }
    const char *cookie() const { return response; }
    bool browser() const;
    unsigned uploadSize() const { return length; }
    bool issuedBrowserCode() const { return invited; }
    NetworkChange network{};
    WorkspacePrefs prefs{};
    uint8_t target = 0, start = 0;

  private:
    enum class Route { First, Info, App, Control, Update, Browser, Pair } route = Route::First;
    char line[256], host[16]{}, origin[16]{}, response[144]{};
    unsigned used = 0, total = 0, length = 0;
    bool cr = false, body = false, json = false, marker = false;
    bool invited = false, hostSeen = false, cookies = false, auth = false;
    uint32_t peer = 0;
    bool temporary = false;
    Digest candidate{};

    int header(const Digest &verifier, const Remote *remote);
    int beginBody();
    int command(State &state, Remote &remote);
    bool authorized(const Digest &verifier, const Remote *remote);
};
} // namespace tv
