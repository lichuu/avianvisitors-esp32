// The markup of the setup pages, apart from the web server that sends them.
#pragma once

#include <Arduino.h>
#include <vector>

#include "settings.h"

// How the frame is doing, for the top of the page.
struct PageStatus {
  bool atHome;      // on the home network, on a frame that is set up
  String battery;   // a line on the battery, or empty
  String updates;   // how the last look for an update went (at home only)
  String prometheus;  // what went wrong with sending the battery's level, or empty
};

// The setup form, filled in with the current settings. The saved Wi-Fi
// password is left out: anyone near can join the frame's own network.
String setupPage(const Settings &settings, const std::vector<String> &networks, const PageStatus &status);

// A page with a heading and a paragraph of (already escaped) HTML.
String messagePage(const String &heading, const String &html);

String escapeHtml(const String &text);

// True if `posix` is one of the time zones the form offers.
bool knownTimezone(const String &posix);
