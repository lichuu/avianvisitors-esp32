// Which birds to draw: BirdWeather's most-detected species around a postal
// code, or at one station. A port of upstream's frame/birdweather.py.
#pragma once

#include <Arduino.h>
#include <vector>

#include "settings.h"

struct Sighting {
  String sci;
  uint32_t count;
  bool isNew = false;  // never heard here before this week: see lib/firsts
};

// Fills `birds` with up to ten species the asset pack can draw, most heard
// first. Returns false if a lookup failed; true with no birds means nothing
// drawable was heard.
bool fetchBirds(const Settings &settings, const uint8_t *pack, std::vector<Sighting> &birds);

// The most heard birds of a whole calendar year, and a line with its totals:
// "2026: 115 species, 127,264 calls". False if the lookup failed or the year
// has too little in it to look back on.
bool fetchYear(const Settings &settings, const uint8_t *pack, int year, std::vector<Sighting> &birds, String &totals);

struct Station {
  String id, name;
  float lat, lon, miles;
};

// The BirdWeather stations heard from this week around a postal code, nearest
// first, for the setup page's map. `lat` and `lon` come back as the postal
// code's own position. Returns false if a lookup failed.
bool nearbyStations(const String &zip, const String &country, float &lat, float &lon, std::vector<Station> &stations);

// The two-letter US state of the postal code last looked up, or "".
String postalState();
