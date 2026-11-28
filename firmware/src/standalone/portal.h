// First-run setup: the frame becomes a Wi-Fi network with one page on it.
#pragma once

#include "settings.h"

// Serves the setup page on the "Avian Frame" network until the owner saves
// (then restarts) or nobody visits for a while (then returns).
void runPortal(Settings &settings);
