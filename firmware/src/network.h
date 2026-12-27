#pragma once
#include "usb.h"

namespace tv {
void startNetwork(Join &join, State &state);
void joinNetwork(Join &join, State &state, bool saved = false);
bool rememberNetwork(const State &state);
bool remembered();
bool invitePhone(State &state);
void disconnectNetwork(State &state);
void pollNetwork(State &state, void (*refresh)());
const char *address();
} // namespace tv
