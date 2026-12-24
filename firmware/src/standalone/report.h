// Optional health reports. After a wake the frame can post what it did, its
// battery and its firmware to a server you run: server/app.py takes them at
// POST /report and shows them on the settings port at /debug.
//
// Off unless the owner gives an address on the setup page (or the build sets
// one with -D REPORT_URL="https://host/report"), so a frame that has been given
// away never calls anyone on its own. A report carries no
// network name, password, station or location; see send() for every field.
#pragma once

#include <Arduino.h>

namespace report {

// Where reports go; empty for nowhere. Call once at boot, before the rest.
void sendTo(const String &url);
bool enabled();

// Whether the battery is on a charger, for the next report.
void charging(bool on);

// What this wake ended up doing ("no change; skip", "panel updated", ...).
// The next report carries it.
void outcome(const String &what);

// Whether the running firmware differs from the one last reported (true from
// the first boot after an update, or after a flash over USB, until a report
// gets through). Always false with nowhere to report. Call once at boot.
bool firmwareChanged();

// Post a report now, if Wi-Fi is up. `event` says why: "wake",
// "new firmware" or "asked", and `size` how large the picture is drawn. Gives
// back what the server had to say.
bool send(const char *event, int size, String *answer = nullptr);

// Notes that the change the server asked for, by its number, has been made or
// refused, so that the next report says so and the server stops asking.
void granted(int wish, const String &error);

}  // namespace report
