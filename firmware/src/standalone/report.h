// Optional health reports. After a wake the frame can post what it did, its
// battery and its firmware to a server you run: server/app.py takes them at
// POST /report and shows them on the settings port at /debug.
//
// It can also push the battery's level to the owner's own Prometheus, or
// anything else that takes its remote writes.
//
// Both are off unless the owner gives an address on the setup page (or the
// build sets one for reports, with -D REPORT_URL="https://host/report"), so a
// frame that has been given away never calls anyone on its own. Neither
// carries a network name, password, station or location; see send() and push()
// for every field.
#pragma once

#include <Arduino.h>

namespace report {

// Where reports and the battery's level go; empty for nowhere. Call at boot,
// before the rest, and when they change.
void sendTo(const String &reports, const String &prometheus);
bool enabled();  // either of them

// Someone is at the frame: addresses given up on for the day get another chance.
void tryAgain();

// How the battery is, for the next report: millivolts (0 for no battery), the
// level in percent, and whether it is on a charger.
void battery(int millivolts, int percent, bool charging);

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

// Send the battery's level to Prometheus now, if there is one and Wi-Fi is up.
bool push();

// Why the last push failed, for the owner; empty if it did not.
String pushProblem();

// Notes that the change the server asked for, by its number, has been made or
// refused, so that the next report says so and the server stops asking.
void granted(int wish, const String &error);

}  // namespace report
