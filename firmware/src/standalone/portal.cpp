#include "portal.h"

#include <DNSServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <WiFi.h>

#include <ArduinoJson.h>
#include <vector>

#include "birds.h"
#include "setup_page.h"
#include "update.h"

namespace {

constexpr char NETWORK[] = "Avian Frame";
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;

Settings fromForm(WebServer &form, Settings next) {
  bool wasUpsideDown = next.upsideDown;
  String typed = form.arg("ssid2");
  typed.trim();
  next.ssid = typed.length() ? typed : form.arg("ssid");
  next.password = form.arg("password");
  next.useStation = form.arg("source") == "station";
  next.zip = form.arg("zip");
  next.zip.trim();
  next.country = form.arg("country");
  next.country.trim();
  next.country.toLowerCase();
  if (next.country.length() != 2) next.country = "us";
  long station = form.arg("station").toInt();
  next.station = station > 0 ? String(station) : String();
  next.names = form.hasArg("names");
  next.eyebrow = form.hasArg("eyebrow");
  next.pollMinutes = constrain(form.arg("poll").toInt(), 15, 360);
  next.redrawMode = constrain(form.arg("redraw").toInt(), 0, 3);
  next.redrawGapHours = constrain(form.arg("redrawGap").toInt(), 1, 24);
  next.redrawHour = constrain(form.arg("redrawHour").toInt(), 0, 23);
  if (knownTimezone(form.arg("timezone"))) next.timezone = form.arg("timezone");
  next.quietStart = constrain(form.arg("quietStart").toInt(), 0, 23);
  next.quietEnd = constrain(form.arg("quietEnd").toInt(), 0, 23);
  next.upsideDown = form.hasArg("upsideDown");
  next.mat = form.hasArg("mat");
  next.batteryMah = constrain(form.arg("batteryMah").toInt(), 500, 30000);
  next.reportUrl = form.arg("reportUrl");
  next.reportUrl.trim();
  if (!next.reportUrl.startsWith("http://") && !next.reportUrl.startsWith("https://")) next.reportUrl = "";
  if (form.hasArg("art")) next.art = form.arg("art");
  if (form.hasArg("holidayArt")) next.holidayArt = form.arg("holidayArt");
  Settings before = next;
  next.align(form.arg("matLeft").toFloat(), form.arg("matRight").toFloat(), form.arg("matTop").toFloat(),
             form.arg("matBottom").toFloat());
  // The rulers were read with the picture the old way up. If it is being
  // turned over and the readings were left alone, turn them over with it.
  bool sameReadings = next.matLeft == before.matLeft && next.matRight == before.matRight &&
                      next.matTop == before.matTop && next.matBottom == before.matBottom;
  next.matCheck = next.aligned() && (!sameReadings || before.matCheck);
  if (next.aligned() && sameReadings && next.upsideDown != wasUpsideDown) {
    next.matLeft = 1200 - before.matRight, next.matRight = 1200 - before.matLeft;
    next.matTop = 1600 - before.matBottom, next.matBottom = 1600 - before.matTop;
  }
  next.verified = false;
  return next;
}

}  // namespace

// The setup page's map. The phone cannot reach the internet from the frame's
// network, so the frame fetches each map tile from OpenStreetMap and passes
// it on. One connection is kept open across tiles: a fresh TLS handshake for
// each would make a nine-tile map take a quarter of a minute.
// Returns the tile's size, or a negative HTTP status.
int relayTile(int z, int x, int y, WebServer *server) {
  static WiFiClientSecure tls;
  static HTTPClient http;
  static bool ready = false;
  if (!ready) {
    tls.setInsecure();   // public map pictures; see the note in birds.cpp
    http.setReuse(true);
    http.setTimeout(15000);
    http.setUserAgent("AvianVisitors-frame/1.0 (setup map)");
    ready = true;
  }
  char url[96];
  snprintf(url, sizeof url, "https://tile.openstreetmap.org/%d/%d/%d.png", z, x, y);
  if (!http.begin(tls, url)) return -1;
  int status = http.GET(), size = http.getSize();
  if (status != HTTP_CODE_OK || size <= 0 || size > 200000) {
    http.end();
    return status == HTTP_CODE_OK ? -1 : -abs(status);
  }
  if (server) {
    server->sendHeader("Cache-Control", "max-age=86400");
    server->setContentLength(size);
    server->send(200, "image/png", "");
  }
  uint8_t chunk[1024];
  Stream &body = http.getStream();
  int left = size;
  uint32_t last = millis();
  while (left > 0 && millis() - last < 10000) {
    int got = body.readBytes(chunk, min<int>(sizeof chunk, left));
    if (got <= 0) continue;
    if (server) server->client().write(chunk, got);
    left -= got;
    last = millis();
  }
  http.end();
  return left ? -1 : size;
}

// Joins the owner's Wi-Fi (the frame's own network stays up), asks BirdWeather
// for the stations near a postal code, and returns the page's JSON.
static String findStations(const String &ssid, const String &password, const String &zip, const String &country) {
  JsonDocument out;
  out["state"] = "done";
  if (WiFi.status() != WL_CONNECTED || WiFi.SSID() != ssid) {
    WiFi.begin(ssid.c_str(), password.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) delay(100);
  }
  float lat = 0, lon = 0;
  std::vector<Station> stations;
  if (WiFi.status() != WL_CONNECTED) {
    out["error"] = "The frame could not join that Wi-Fi. Check the password, and that it is a 2.4 GHz network.";
  } else if (!nearbyStations(zip, country, lat, lon, stations)) {
    out["error"] = "The frame is online but could not look that postal code up. Check it and the country, then try again.";
  } else {
    out["lat"] = lat;
    out["lon"] = lon;
    JsonArray list = out["stations"].to<JsonArray>();
    for (const Station &s : stations) {
      JsonObject row = list.add<JsonObject>();
      row["id"] = s.id;
      row["name"] = s.name;
      row["lat"] = s.lat;
      row["lon"] = s.lon;
      row["miles"] = roundf(s.miles * 10) / 10;
    }
  }
  String text;
  serializeJson(out, text);
  return text;
}

void runPortal(Settings &settings, const std::function<void()> &drawRulers) {
  String lookupSsid, lookupPassword, lookupZip, lookupCountry, lookupResult = "{\"state\":\"idle\"}";
  bool lookupPending = false, rulersPending = false;
  WiFi.mode(WIFI_AP_STA);
  std::vector<String> networks;
  int found = WiFi.scanNetworks();
  for (int i = 0; i < found; i++) {
    String name = WiFi.SSID(i);
    if (name.length() && std::find(networks.begin(), networks.end(), name) == networks.end()) networks.push_back(name);
  }
  WiFi.softAP(NETWORK);
  IPAddress address = WiFi.softAPIP();

  // Answering every name with this address is what makes a phone pop the page up.
  DNSServer dns;
  dns.start(53, "*", address);
  WebServer server(80);
  uint32_t lastVisit = millis();
  bool saved = false;

  server.on("/", HTTP_GET, [&] {
    lastVisit = millis();
    server.send(200, "text/html", setupPage(settings, networks));
  });
  server.on("/save", HTTP_POST, [&] {
    lastVisit = millis();
    Settings next = fromForm(server, settings);
    if (!next.complete()) {
      server.send(400, "text/html",
                  messagePage("Almost", "<p>Choose a Wi-Fi network and enter a postal code or station number.</p>"
                                        "<p><a href=/>Back</a></p>"));
      return;
    }
    if (next.art != settings.art || next.holidayArt != settings.holidayArt) checkSoon();  // fetch the chosen artwork at the first wake
    settings = next;
    settings.save();
    server.send(200, "text/html",
                messagePage("Saved", "<p>The frame is joining <b>" + escapeHtml(settings.ssid) +
                                         "</b> and will draw your birds in about a minute.</p><p>If the setup screen "
                                         "comes back, the Wi-Fi password was not accepted: join <b>Avian Frame</b> "
                                         "again and re-enter it.</p>"));
    saved = true;
  });
  // "Find stations": answer at once, do the slow part in the loop below, and
  // let the page poll. See STATION_PICKER in setup_page.cpp.
  server.on("/stations", HTTP_POST, [&] {
    lastVisit = millis();
    lookupSsid = server.arg("ssid");
    lookupPassword = server.arg("password");
    lookupZip = server.arg("zip");
    lookupCountry = server.arg("country");
    lookupCountry.toLowerCase();
    if (lookupCountry.length() != 2) lookupCountry = "us";
    lookupResult = "{\"state\":\"working\"}";
    lookupPending = true;
    server.send(202, "application/json", lookupResult);
  });
  server.on("/stations", HTTP_GET, [&] {
    lastVisit = millis();
    server.send(200, "application/json; charset=utf-8", lookupResult);
  });
  // The panel takes half a minute to draw: answer first, draw in the loop below.
  server.on("/rulers", HTTP_POST, [&] {
    lastVisit = millis();
    rulersPending = true;
    server.send(202, "text/plain", "");
  });
  server.on("/tile", HTTP_GET, [&] {
    lastVisit = millis();
    int z = server.arg("z").toInt(), x = server.arg("x").toInt(), y = server.arg("y").toInt();
    bool sane = z >= 3 && z <= 15 && x >= 0 && y >= 0 && x < (1 << z) && y < (1 << z);
    if (!sane || WiFi.status() != WL_CONNECTED || relayTile(z, x, y, &server) < 0) {
      server.send(sane ? 502 : 400, "text/plain", "");
    }
  });
  server.onNotFound([&] {
    server.sendHeader("Location", "http://" + address.toString() + "/");
    server.send(302, "text/plain", "");
  });
  server.begin();
  Serial.printf("setup page on Wi-Fi \"%s\", http://%s/\n", NETWORK, address.toString().c_str());

  while (millis() - lastVisit < IDLE_TIMEOUT_MS) {
    dns.processNextRequest();
    server.handleClient();
    if (lookupPending) {
      lookupPending = false;
      lookupResult = findStations(lookupSsid, lookupPassword, lookupZip, lookupCountry);
      lastVisit = millis();
    }
    if (rulersPending) {
      rulersPending = false;
      drawRulers();
      lastVisit = millis();
    }
    if (saved) {
      delay(1500);  // let the confirmation page reach the phone
      ESP.restart();
    }
    delay(2);
  }
  server.stop();
  dns.stop();
  WiFi.softAPdisconnect(true);
}
