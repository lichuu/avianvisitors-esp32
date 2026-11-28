// Which birds to draw: BirdWeather's most-detected species around a postal
// code, or at one station. A port of upstream's frame/birdweather.py.
#pragma once

#include <Arduino.h>
#include <vector>

#include "settings.h"

struct Sighting {
  String sci;
  uint32_t count;
};

// Fills `birds` with up to ten species the asset pack can draw, most heard
// first. Returns false if a lookup failed; true with no birds means nothing
// drawable was heard.
bool fetchBirds(const Settings &settings, const uint8_t *pack, std::vector<Sighting> &birds);

// The two-letter US state of the postal code last looked up, or "".
String postalState();
