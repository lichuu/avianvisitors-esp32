// First-run setup: the frame becomes a Wi-Fi network with one page on it.
#pragma once

#include <functional>

#include "settings.h"

// Serves the setup page on the "Avian Frame" network until the owner saves
// (then restarts) or nobody visits for a while (then returns). `drawRulers`
// puts the alignment rulers on the panel when the page asks for them.
void runPortal(Settings &settings, const std::function<void()> &drawRulers);

class WebServer;
// Fetches one OpenStreetMap tile and, given a server, sends it to that
// server's current client. Returns its size in bytes, or less than zero.
int relayTile(int z, int x, int y, WebServer *server);
