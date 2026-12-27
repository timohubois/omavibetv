#pragma once

#include "display.h"
#include <array>
#include <stddef.h>

namespace tv {
enum class Reply { None, Hello, Applied, Invalid, Join, Disconnect, Save, Forget, Invite };

using Digest = std::array<uint8_t, 32>;
Digest digest(const void *data, size_t size);

struct Join {
    char ssid[33], key[65], device[33], zone[81];
    Digest verifier;
    void clear();
};

struct NetworkChange {
    char ssid[33], key[65];
    int offset;
};
bool decodeNetwork(JsonObjectConst doc, NetworkChange& change);

// A null provisioning destination means LAN control: no USB management commands.
Reply request(const char *line, State &state, Join *join);

// One newline-delimited request at a time. A malformed/oversize frame is
// discarded up to the delimiter, never reinterpreted as a second command.
class Usb {
  public:
    Reply feed(char byte, State &state, Join *join = nullptr);

  private:
    char buffer[512];
    unsigned used = 0;
    bool discard = false;
};
} // namespace tv
