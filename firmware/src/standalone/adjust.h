// Changes to the picture that a program may ask for: on the home network
// through the frame's page (GET and POST /api/settings), or left with the
// report server for the frame to pick up when it next reports.
//
//   {"size": 110, "names": true, "eyebrow": false, "mat": [17.5, 100.5, 21, 141]}
//
// Any of them may be left out. "size" is a percentage, "mat" the four ruler
// readings (left, right, top, bottom) or null for the usual place. Nothing
// here can touch the Wi-Fi, the place or the updates: the report server is
// reached without checking its certificate.
#pragma once

#include <ArduinoJson.h>

#include "settings.h"

// Makes every change in `wish`, or none of them and says why in `error`.
// `atHome` also allows "reports" and "prometheus", the addresses reports and
// the battery's level go to ("" for nowhere).
bool adjust(Settings &settings, JsonObjectConst wish, bool atHome, String &error);

// The same settings as they are now.
void describe(const Settings &settings, JsonObject out);
