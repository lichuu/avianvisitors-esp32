// The markup of the setup pages, apart from the web server that sends them.
#pragma once

#include <Arduino.h>
#include <vector>

#include "settings.h"

// The setup form, filled in with the current settings.
String setupPage(const Settings &settings, const std::vector<String> &networks);

// A page with a heading and a paragraph of (already escaped) HTML.
String messagePage(const String &heading, const String &html);

String escapeHtml(const String &text);

// True if `posix` is one of the time zones the form offers.
bool knownTimezone(const String &posix);
