#pragma once
#include "usb.h"

namespace tv {
// Stored in the one EEPROM sector, never the SDK's own Wi-Fi settings.
// A reset during replacement can require USB setup again, never a partial join.
bool loadProfile(Join &network, State &state, Digest *phone = nullptr);
bool saveProfile(const Join &network, const State &state, const Digest &phone = {});
// Update only the requested fields, never transient display state.
bool flushDisplayEdits(State &state, bool immediate = false);
bool saveWorkspace(uint8_t target, const WorkspacePrefs &prefs, const Bookmark* held = nullptr);
bool saveAccess(const Digest &desktop, const Digest &phone);
bool forgetNetwork();
bool blankProfile();
bool forgetProfile();
} // namespace tv
