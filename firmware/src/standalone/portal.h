// The frame's web page. Until the frame is set up, and whenever the button is
// held, it is on a Wi-Fi network of the frame's own. For a few minutes after
// someone presses the button or plugs a cable in, it is on the home network,
// at http://avian-frame.local/, and takes changes from programs too: adjust.h.
#pragma once

#include <functional>

#include "settings.h"

// What the page needs from the rest of the frame.
struct PageHooks {
  String battery;                    // a line on how it is doing, or empty
  String prometheus;                 // what went wrong with sending the battery's level, or empty
  std::function<void()> drawRulers;  // puts the alignment rulers on the panel
  std::function<void()> startAgain;  // begins afresh with the settings just saved; does not return
  // For the home network only.
  String updates;  // how the last look for an update went
  // Looks for an update and installs it. Calls `installing` before that, which
  // ends in a restart; otherwise returns how the look went.
  std::function<String(const std::function<void()> &installing)> update;
  std::function<bool()> pressed;     // whether the button is down
  std::function<bool()> stay;        // whether to stay up with nobody visiting: the frame is on a cable
};

// The name the frame goes by on the home network.
constexpr char HOME_NAME[] = "avian-frame";

// Serves the page on the "Avian Frame" network until the owner saves or
// nobody visits for a while.
void runPortal(Settings &settings, const PageHooks &frame);

// Serves it on the home network, which has to be joined already, until nobody
// visits for a few minutes. True if the picture should be drawn again: the
// button was pressed, or a program changed something.
bool runAtHome(Settings &settings, const PageHooks &frame);

class WebServer;
// Fetches one OpenStreetMap tile and, given a server, sends it to that
// server's current client. Returns its size in bytes, or less than zero.
int relayTile(int z, int x, int y, WebServer *server);
