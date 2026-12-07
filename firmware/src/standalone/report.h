// Optional health reports. After a wake the frame can post what it did, its
// battery and its firmware to a server you run: server/app.py takes them at
// POST /report and shows them on the settings port at /debug.
//
// Off unless the build sets -D REPORT_URL="https://host/report", so a frame
// that has been given away never calls anyone on its own. A report carries no
// network name, password, station or location; see send() for every field.
#pragma once

#include <Arduino.h>

namespace report {

bool enabled();

// What this wake ended up doing ("no change; skip", "panel updated", ...).
// The next report carries it.
void outcome(const String &what);

// Whether the running firmware differs from the one last reported (true from
// the first boot after an update, or after a flash over USB, until a report
// gets through). Always false in a build without REPORT_URL. Call once at boot.
bool firmwareChanged();

// Post a report now, if Wi-Fi is up. `event` says why: "wake",
// "new firmware" or "asked".
bool send(const char *event);

}  // namespace report
