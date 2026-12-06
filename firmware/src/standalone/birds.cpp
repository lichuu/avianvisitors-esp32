#include "birds.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <collage.h>

namespace {

constexpr char BIRDWEATHER[] = "https://app.birdweather.com/graphql";
constexpr char GEOCODER[] = "https://api.zippopotam.us/";
constexpr int TARGET = 10;       // birds on the frame
constexpr int LOOKBACK_DAYS = 7;
constexpr int SEARCH_MILES[] = {15, 30, 50};

// Both services publish open data and nothing private is sent, so the
// connection is encrypted but the certificate is not checked: a pinned root
// would stop a gifted frame working the day it expired.
bool request(const String &url, const String *body, JsonDocument &reply) {
  WiFiClientSecure tls;
  tls.setInsecure();
  HTTPClient http;
  http.setTimeout(20000);
  http.setUserAgent("AvianVisitors-frame/1.0");
  if (!http.begin(tls, url)) return false;
  int status;
  if (body) {
    http.addHeader("Content-Type", "application/json");
    status = http.POST(*body);
  } else {
    status = http.GET();
  }
  bool ok = status == HTTP_CODE_OK && !deserializeJson(reply, http.getStream());
  if (!ok) Serial.printf("%s: HTTP %d\n", url.c_str(), status);
  http.end();
  return ok;
}

// A postal code's coordinates never move, so they are looked up once.
bool geocode(const Settings &settings, float &lat, float &lon) {
  String key = settings.country + "/" + settings.zip;
  key.toLowerCase();
  Preferences cache;
  cache.begin("geocode");
  if (cache.getString("key", "") == key) {
    lat = cache.getFloat("lat");
    lon = cache.getFloat("lon");
    return true;
  }
  String zip = settings.zip;
  zip.replace(" ", "%20");
  JsonDocument reply;
  if (!request(String(GEOCODER) + settings.country + "/" + zip, nullptr, reply)) return false;
  JsonVariant place = reply["places"][0];
  if (place.isNull()) return false;
  lat = place["latitude"].as<String>().toFloat();
  lon = place["longitude"].as<String>().toFloat();
  cache.putString("state", place["state abbreviation"] | "");
  cache.putString("key", key);
  cache.putFloat("lat", lat);
  cache.putFloat("lon", lon);
  return true;
}

bool topSpecies(const String &query, const uint8_t *pack, std::vector<Sighting> &birds) {
  JsonDocument body, reply;
  body["query"] = query;
  String text;
  serializeJson(body, text);
  if (!request(BIRDWEATHER, &text, reply) || !reply["data"]["topSpecies"].is<JsonArray>()) return false;
  birds.clear();
  for (JsonVariant row : reply["data"]["topSpecies"].as<JsonArray>()) {
    const char *sci = row["species"]["scientificName"];
    if (sci && collage::drawable(pack, sci)) birds.push_back({sci, row["count"] | 1u});
  }
  return true;
}

}  // namespace

bool nearbyStations(const String &zip, const String &country, float &lat, float &lon, std::vector<Station> &stations) {
  Settings where;
  where.zip = zip;
  where.country = country;
  if (!geocode(where, lat, lon)) return false;
  stations.clear();
  // Wide enough to find a few in the countryside; a town fills the first box.
  for (int miles : {20, 60}) {
    float dlat = miles / 69.0f;
    float dlon = miles / (69.0f * max(0.2f, cosf(lat * DEG_TO_RAD)));
    char query[320];
    snprintf(query, sizeof query,
             "{ stations(period: {count: %d, unit: \"day\"}, ne: {lat: %f, lon: %f}, sw: {lat: %f, lon: %f}, "
             "first: 150) { nodes { id name coords { lat lon } } } }",
             LOOKBACK_DAYS, lat + dlat, lon + dlon, lat - dlat, lon - dlon);
    JsonDocument body, reply;
    body["query"] = query;
    String text;
    serializeJson(body, text);
    if (!request(BIRDWEATHER, &text, reply) || !reply["data"]["stations"]["nodes"].is<JsonArray>()) return false;
    stations.clear();
    for (JsonVariant node : reply["data"]["stations"]["nodes"].as<JsonArray>()) {
      if (node["coords"]["lat"].isNull() || node["id"].isNull()) continue;
      Station s;
      s.id = node["id"].as<String>();
      s.name = node["name"] | "";
      s.lat = node["coords"]["lat"];
      s.lon = node["coords"]["lon"];
      float north = (s.lat - lat) * 69.0f, east = (s.lon - lon) * 69.0f * cosf(lat * DEG_TO_RAD);
      s.miles = sqrtf(north * north + east * east);
      stations.push_back(s);
    }
    if (stations.size() >= 3) break;
  }
  std::sort(stations.begin(), stations.end(), [](const Station &a, const Station &b) { return a.miles < b.miles; });
  if (stations.size() > 40) stations.resize(40);
  return true;
}

String postalState() {
  Preferences cache;
  cache.begin("geocode", true);
  return cache.getString("state", "");
}

bool fetchBirds(const Settings &settings, const uint8_t *pack, std::vector<Sighting> &birds) {
  char query[360];
  bool ok = false;
  if (settings.useStation) {
    snprintf(query, sizeof query,
             "{ topSpecies(stationIds: [\"%ld\"], period: {count: %d, unit: \"day\"}, limit: 60) "
             "{ count species { scientificName } } }",
             settings.station.toInt(), LOOKBACK_DAYS);
    ok = topSpecies(query, pack, birds);
  } else {
    float lat, lon;
    if (!geocode(settings, lat, lon)) return false;
    // Widen the search only until the frame is full, to stay as local as the data allows.
    for (int miles : SEARCH_MILES) {
      float dlat = miles / 69.0f;
      float dlon = miles / (69.0f * max(0.2f, cosf(lat * DEG_TO_RAD)));
      snprintf(query, sizeof query,
               "{ topSpecies(period: {count: %d, unit: \"day\"}, ne: {lat: %f, lon: %f}, "
               "sw: {lat: %f, lon: %f}, limit: 60) { count species { scientificName } } }",
               LOOKBACK_DAYS, lat + dlat, lon + dlon, lat - dlat, lon - dlon);
      if (!topSpecies(query, pack, birds)) break;
      ok = true;
      if (int(birds.size()) >= TARGET) break;
    }
  }
  if (!ok) return false;
  std::stable_sort(birds.begin(), birds.end(), [](const Sighting &a, const Sighting &b) { return a.count > b.count; });
  if (int(birds.size()) > TARGET) birds.resize(TARGET);
  return true;
}
