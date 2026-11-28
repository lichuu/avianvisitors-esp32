// The frame's local time, without asking the owner for a time zone.
#pragma once

#include "settings.h"

// Sets the process time zone from what was last worked out. Call at boot.
void restoreTimezone();

// Works the time zone out and applies it. `state` is the two-letter US state
// of the frame's postal code, when known. Call with Wi-Fi up.
void resolveTimezone(const Settings &settings, const String &state);
