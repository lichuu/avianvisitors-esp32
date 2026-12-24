// Updates over Wi-Fi for a frame that lives in someone else's house.
//
// Every few hours the frame fetches a small manifest from UPDATE_URL (any static
// host: an R2 bucket, GitHub Pages). The manifest names the current firmware
// and asset pack and is signed with the owner's key, so a frame only installs
// what tools/publish.py produced. With no include/update_config.h this is all
// compiled out and the frame never phones anywhere but BirdWeather.
#pragma once

#include <Arduino.h>
#include <cstdint>
#include <functional>

// Installs newer firmware or artwork if the manifest offers any; restarts if
// it installed something. `pack` is the mapped asset pack, or null if the
// frame has none it can read, in which case the check is not rate-limited.
// `art` is the illustration set the owner chose (a key of the manifest's
// "art"), or "" for the built-in art. Call with Wi-Fi up.
//
// Someone waiting for it (`now`) is not held to the few hours either.
// `installing` is called just before anything is downloaded, with what it is
// ("Updating to 1.4.0"). Returns how it went, if the frame is still running.
using Installing = std::function<void(const String &what)>;
enum class Looked { NOT_YET, NOTHING_NEW, NO_ANSWER, FAILED };
Looked checkForUpdate(const uint8_t *pack, const char *art, bool now = false,
                      const Installing &installing = nullptr);

// Allows an update that has failed too often another try: the owner asked.
void tryAgain();

// True if `art` is not the set last asked for, so it should be fetched without
// waiting for the usual check: the owner chose another, or the holidays began.
bool artworkDue(const char *art);

// True if a signed manifest can be had: a new version that manages this much
// can always be replaced by a newer one.
bool updatesReachable();

// Makes the next wake check for an update, whenever the last check was.
void checkSoon();

// Where this build looks for updates, or "" if it never does.
const char *updateUrl();
