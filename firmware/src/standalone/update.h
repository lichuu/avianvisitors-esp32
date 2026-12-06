// Updates over Wi-Fi for a frame that lives in someone else's house.
//
// Once a day the frame fetches a small manifest from UPDATE_URL (any static
// host: an R2 bucket, GitHub Pages). The manifest names the current firmware
// and asset pack and is signed with the owner's key, so a frame only installs
// what tools/publish.py produced. With no include/update_config.h this is all
// compiled out and the frame never phones anywhere but BirdWeather.
#pragma once

#include <cstdint>

// Installs newer firmware or artwork if the manifest offers any; restarts if
// it installed something. `pack` is the mapped asset pack, or null if the
// frame has none it can read, in which case the check is not rate-limited.
// Call with Wi-Fi up.
void checkForUpdate(const uint8_t *pack);

// Where this build looks for updates, or "" if it never does.
const char *updateUrl();
