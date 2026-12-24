#include "birds.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <collage.h>
#include <firsts.h>

namespace {

constexpr char BIRDWEATHER[] = "https://app.birdweather.com/graphql";
constexpr char GEOCODER[] = "https://api.zippopotam.us/";
constexpr int TARGET = 10;       // birds on the frame
constexpr int LOOKBACK_DAYS = 7;
constexpr int SEARCH_MILES[] = {15, 30, 50};
constexpr int YEAR_TARGET = 12, YEAR_LEAST = 5;  // birds on the year's picture, and what it takes to have one
constexpr time_t CLOCK_IS_SET = 1600000000;

// A year of a city's birds is a long reply: it goes in the PSRAM, since the
// secure connection wants most of the fast memory.
struct BigMemory : ArduinoJson::Allocator {
  void *allocate(size_t size) override { return ps_malloc(size); }
  void deallocate(void *at) override { free(at); }
  void *reallocate(void *at, size_t size) override { return ps_realloc(at, size); }
} bigMemory;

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

bool ask(const String &query, JsonDocument &reply) {
  JsonDocument body;
  body["query"] = query;
  String text;
  serializeJson(body, text);
  return request(BIRDWEATHER, &text, reply) && reply["data"]["topSpecies"].is<JsonArray>();
}

// Calls visit(scientific name, calls) for each species in a reply.
template <typename Visit>
void eachSpecies(JsonDocument &reply, Visit visit) {
  for (JsonVariant row : reply["data"]["topSpecies"].as<JsonArray>()) {
    if (const char *sci = row["species"]["scientificName"]) visit(sci, row["count"] | 1u);
  }
}

// Where to ask about, as the arguments of a BirdWeather query: the owner's
// station, or a box reaching `miles` each way from the postal code.
bool whereOf(const Settings &settings, int miles, String &where) {
  char text[128];
  if (settings.useStation) {
    snprintf(text, sizeof text, "stationIds: [\"%ld\"]", settings.station.toInt());
  } else {
    float lat, lon;
    if (!geocode(settings, lat, lon)) return false;
    float dlat = miles / 69.0f, dlon = miles / (69.0f * max(0.2f, cosf(lat * DEG_TO_RAD)));
    snprintf(text, sizeof text, "ne: {lat: %f, lon: %f}, sw: {lat: %f, lon: %f}", lat + dlat, lon + dlon, lat - dlat, lon - dlon);
  }
  where = text;
  return true;
}

String speciesQuery(const String &where, const String &period, int limit) {
  return "{ topSpecies(" + where + ", period: {" + period + "}, limit: " + limit + ") { count species { scientificName } } }";
}

// ---- the birds already heard here: see lib/firsts ----

template <typename T>
void loadList(Preferences &store, const char *key, std::vector<T> &list) {
  list.resize(store.getBytesLength(key) / sizeof(T));
  if (!list.empty()) store.getBytes(key, list.data(), list.size() * sizeof(T));
}

void saveBook(Preferences &store, const firsts::Book &book) {
  store.putBytes("known", book.known.data(), book.known.size() * sizeof book.known[0]);
  if (book.fresh.empty()) store.remove("fresh");
  else store.putBytes("fresh", book.fresh.data(), book.fresh.size() * sizeof book.fresh[0]);
}

// Opens the list kept for `where`, or starts one from BirdWeather's records.
// Without the records there is no list, and none sparkles: they are asked for again
// the next day.
bool openBook(Preferences &store, const String &where, uint32_t today, firsts::Book &book) {
  if (store.getString("where", "") == where) {
    loadList(store, "known", book.known);
    loadList(store, "fresh", book.fresh);
    return true;
  }
  if (store.getUInt("tried", 0) == today) return false;
  store.putUInt("tried", today);
  // Everything ever heard, or the past year where that is too much to ask.
  for (const char *period : {"count: 10, unit: \"year\"", "count: 12, unit: \"month\""}) {
    JsonDocument reply(&bigMemory);
    if (!ask(speciesQuery(where, period, firsts::MOST_KNOWN), reply)) continue;
    eachSpecies(reply, [&](const char *sci, uint32_t calls) { book.learn(firsts::hashOf(sci), calls); });
    if (book.known.empty()) return false;
    book.fresh.clear();
    saveBook(store, book);
    store.putString("where", where);
    book.changed = false;
    Serial.printf("birds: %u species known here\n", unsigned(book.known.size()));
    return true;
  }
  return false;
}

// The species in `reply` that the pack can draw, with the new ones marked.
void sightingsIn(JsonDocument &reply, const String &where, const uint8_t *pack, std::vector<Sighting> &birds) {
  time_t now = time(nullptr);
  uint32_t today = now / (24 * 3600);
  Preferences store;
  store.begin("firsts");
  firsts::Book book;
  bool haveBook = now > CLOCK_IS_SET && openBook(store, where, today, book);
  birds.clear();
  eachSpecies(reply, [&](const char *sci, uint32_t calls) {
    // Every species is noted, drawable or not: another set of artwork may have it.
    bool isNew = haveBook && book.meet(firsts::hashOf(sci), calls, today);
    if (collage::drawable(pack, sci)) birds.push_back({sci, calls, isNew});
  });
  if (!haveBook) return;
  book.tidy(today);
  if (book.changed) saveBook(store, book);
}

// 127264 as "127,264".
String withCommas(uint32_t n) {
  String text(n);
  for (int at = int(text.length()) - 3; at > 0; at -= 3) text = text.substring(0, at) + "," + text.substring(at);
  return text;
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
  String where;
  JsonDocument reply(&bigMemory);
  // Widen the search only until the frame is full, to stay as local as the data allows.
  for (int miles : SEARCH_MILES) {
    String wider;
    JsonDocument heard(&bigMemory);
    if (!whereOf(settings, miles, wider)) return false;
    if (!ask(speciesQuery(wider, String("count: ") + LOOKBACK_DAYS + ", unit: \"day\"", 60), heard)) break;
    where = wider;
    reply = std::move(heard);
    int drawable = 0;
    eachSpecies(reply, [&](const char *sci, uint32_t) { drawable += collage::drawable(pack, sci); });
    if (settings.useStation || drawable >= TARGET) break;
  }
  if (!where.length()) return false;
  sightingsIn(reply, where, pack, birds);
  std::stable_sort(birds.begin(), birds.end(), [](const Sighting &a, const Sighting &b) { return a.count > b.count; });
  firsts::choose(birds, TARGET);
  return true;
}

bool fetchYear(const Settings &settings, const uint8_t *pack, int year, std::vector<Sighting> &birds, String &totals) {
  String where;
  if (!whereOf(settings, SEARCH_MILES[0], where)) return false;
  String period = String("from: \"") + year + "-01-01\", to: \"" + year + "-12-31\"";
  String query = speciesQuery(where, period, 60);
  // The totals come with the birds, in one request.
  query = query.substring(0, query.length() - 1) + "counts(" + where + ", period: {" + period + "}) { species detections } }";
  JsonDocument reply(&bigMemory);
  if (!ask(query, reply)) return false;
  birds.clear();
  eachSpecies(reply, [&](const char *sci, uint32_t calls) {
    if (int(birds.size()) < YEAR_TARGET && collage::drawable(pack, sci)) birds.push_back({sci, calls});
  });
  uint32_t species = reply["data"]["counts"]["species"] | 0u, calls = reply["data"]["counts"]["detections"] | 0u;
  if (int(birds.size()) < YEAR_LEAST || !calls) return false;
  totals = String(year) + ": " + species + " species, " + withCommas(calls) + " calls";
  return true;
}
