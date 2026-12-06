#include "portal.h"

#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include <ArduinoJson.h>
#include <vector>

#include "birds.h"
#include "setup_page.h"

namespace {

constexpr char NETWORK[] = "Avian Frame";
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;

Settings fromForm(WebServer &form, Settings next) {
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
  next.verified = false;
  return next;
}

}  // namespace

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

void runPortal(Settings &settings) {
  String lookupSsid, lookupPassword, lookupZip, lookupCountry, lookupResult = "{\"state\":\"idle\"}";
  bool lookupPending = false;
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
