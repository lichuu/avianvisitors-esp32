#include "portal.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <WiFi.h>

#include <ArduinoJson.h>
#include <vector>

#include "adjust.h"
#include "birds.h"
#include "setup_page.h"
#include "update.h"
#include "version.h"

namespace {

constexpr char NETWORK[] = "Avian Frame";
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;
// On the home network the frame waits only a little while for a visit: it is
// on its battery. On a cable it stays up for longer (PageHooks::stay).
constexpr uint32_t NO_VISIT_MS = 3 * 60 * 1000, LAST_VISIT_MS = 5 * 60 * 1000;

Settings fromForm(WebServer &form, Settings next) {
  bool wasUpsideDown = next.upsideDown;
  String typed = form.arg("ssid2");
  typed.trim();
  String wasOn = next.ssid;
  next.ssid = typed.length() ? typed : form.arg("ssid");
  // The page does not show the saved password. Left empty, it stays as it is.
  if (form.arg("password").length() || next.ssid != wasOn) next.password = form.arg("password");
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
  if (form.hasArg("size")) next.size = constrain(form.arg("size").toInt(), Settings::SMALLEST, Settings::LARGEST);
  next.batteryMah = constrain(form.arg("batteryMah").toInt(), 500, 30000);
  next.reportUrl = Settings::webAddress(form.arg("reportUrl"));
  next.prometheus = Settings::webAddress(form.arg("prometheus"));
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

namespace {

// Asks BirdWeather for the stations near a postal code and returns the page's
// JSON. Given a network, joins that first (the frame's own stays up).
String findStations(const String &ssid, const String &password, const String &zip, const String &country) {
  JsonDocument out;
  out["state"] = "done";
  if (ssid.length() && (WiFi.status() != WL_CONNECTED || WiFi.SSID() != ssid)) {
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

// The page and everything it asks for, on either network. What is slow is
// only noted by its request and done in step(), while the page polls.
class Pages {
 public:
  WebServer server{80};
  uint32_t lastVisit = millis();
  bool visited = false, redraw = false;

  Pages(Settings &current, const PageHooks &hooks, bool home, const std::vector<String> &found = {})
      : settings(current), frame(hooks), atHome(home), networks(found), updates(hooks.updates) {
    static const char *headers[] = {"Origin"};
    server.collectHeaders(headers, 1);
    on("/", HTTP_GET, [this] { server.send(200, "text/html", setupPage(settings, networks, {atHome, frame.battery, updates, frame.prometheus})); });
    on("/save", HTTP_POST, [this] { save(); });
    // "Find stations": see STATION_PICKER in setup_page.cpp.
    on("/stations", HTTP_POST, [this] {
      // At home the frame is on the right network already.
      lookupSsid = atHome ? String() : server.arg("ssid");
      lookupPassword = server.arg("password");
      if (!lookupPassword.length() && lookupSsid == settings.ssid) lookupPassword = settings.password;
      lookupZip = server.arg("zip");
      lookupCountry = server.arg("country");
      lookupCountry.toLowerCase();
      if (lookupCountry.length() != 2) lookupCountry = "us";
      lookupResult = "{\"state\":\"working\"}";
      lookupPending = true;
      server.send(202, "application/json", lookupResult);
    });
    on("/stations", HTTP_GET, [this] { server.send(200, "application/json; charset=utf-8", lookupResult); });
    on("/rulers", HTTP_POST, [this] {
      rulersPending = true;
      server.send(202, "text/plain", "");
    });
    on("/tile", HTTP_GET, [this] {
      int z = server.arg("z").toInt(), x = server.arg("x").toInt(), y = server.arg("y").toInt();
      bool sane = z >= 3 && z <= 15 && x >= 0 && y >= 0 && x < (1 << z) && y < (1 << z);
      if (!sane || WiFi.status() != WL_CONNECTED || relayTile(z, x, y, &server) < 0) {
        server.send(sane ? 502 : 400, "text/plain", "");
      }
    });
    if (atHome) {
      on("/update", HTTP_POST, [this] {
        updatePending = true;
        updateState = "checking";
        sendUpdateState();
      });
      on("/update", HTTP_GET, [this] { sendUpdateState(); });
      on("/api/settings", HTTP_GET, [this] { sendSettings(200); });
      on("/api/settings", HTTP_POST, [this] { change(); });
    }
  }

  // Answers whoever is asking, then does what they asked for.
  void step() {
    server.handleClient();
    if (lookupPending) {
      lookupPending = false;
      lookupResult = findStations(lookupSsid, lookupPassword, lookupZip, lookupCountry);
      lastVisit = millis();
    }
    if (rulersPending) {
      rulersPending = false;
      frame.drawRulers();
      lastVisit = millis();
    }
    if (updatePending) {
      updatePending = false;
      updates = frame.update([this] {
        updateState = "installing";
        answerFor(4000);  // until the page has asked how it is going
      });
      updateState = "done";
      lastVisit = millis();
    }
    if (saved) {
      answerFor(1500);  // until the confirmation has reached the phone
      frame.startAgain();
    }
  }

 private:
  Settings &settings;
  const PageHooks &frame;
  const bool atHome;
  const std::vector<String> networks;
  String lookupSsid, lookupPassword, lookupZip, lookupCountry, lookupResult = "{\"state\":\"idle\"}";
  String updates;
  const char *updateState = "done";
  bool lookupPending = false, rulersPending = false, updatePending = false, saved = false;

  void on(const char *path, HTTPMethod method, std::function<void()> answer) {
    server.on(path, method, [this, answer] {
      if (atHome && !fromHere()) return;
      lastVisit = millis();
      visited = true;
      answer();
    });
  }

  // On the home network any web page open on a phone there can send requests
  // this way. Turns away those that did not come from the frame's own page,
  // and any under a name the frame does not know: a site can point its name
  // at this address to read the settings, which say where the owner lives.
  bool fromHere() {
    String host = server.hostHeader(), name = host.substring(0, host.indexOf(':') < 0 ? host.length() : host.indexOf(':'));
    name.toLowerCase();
    IPAddress address;
    if (!address.fromString(name) && name.indexOf('.') >= 0 && !name.endsWith(".local")) {
      server.sendHeader("Location", "http://" + WiFi.localIP().toString() + "/");
      server.send(302, "text/plain", "");
      return false;
    }
    String origin = server.header("Origin");
    if (!origin.length() || origin.equalsIgnoreCase("http://" + host)) return true;
    server.send(403, "text/plain", "");
    return false;
  }

  void answerFor(uint32_t ms) {
    for (uint32_t start = millis(); millis() - start < ms; delay(5)) server.handleClient();
  }

  void sendUpdateState() {
    JsonDocument out;
    out["state"] = updateState;
    out["text"] = updates;
    String text;
    serializeJson(out, text);
    server.send(200, "application/json; charset=utf-8", text);
  }

  void sendSettings(int status, const String &error = "") {
    JsonDocument out;
    describe(settings, out.to<JsonObject>());
    if (error.length()) out["error"] = error;
    out["reports"] = settings.reportUrl;
    out["prometheus"] = settings.prometheus;
    out["version"] = VERSION;
    out["battery"] = frame.battery;
    out["updates"] = updates;
    if (redraw) out["redrawing"] = true;  // off the network for about a minute
    String text;
    serializeJson(out, text);
    server.send(status, "application/json; charset=utf-8", text);
  }

  // What a program asks for: see adjust.h.
  void change() {
    JsonDocument wish;
    String error;
    Settings next = settings;
    if (deserializeJson(wish, server.arg("plain")) || !wish.is<JsonObject>()) error = "send a JSON object, as application/json";
    else adjust(next, wish.as<JsonObjectConst>(), true, error);
    if (error.length()) return sendSettings(400, error);
    JsonDocument before, after;
    describe(settings, before.to<JsonObject>());
    describe(next, after.to<JsonObject>());
    redraw |= before != after;
    settings = next;
    settings.save();
    sendSettings(200);
  }

  void save() {
    Settings next = fromForm(server, settings);
    if (!next.complete()) {
      server.send(400, "text/html",
                  messagePage("Almost", "<p>Choose a Wi-Fi network and enter a postal code or station number.</p>"
                                        "<p><a href=/>Back</a></p>"));
      return;
    }
    if (next.art != settings.art || next.holidayArt != settings.holidayArt) checkSoon();  // fetch the chosen artwork at the first wake
    bool sameWiFi = next.ssid == settings.ssid && next.password == settings.password;
    // These details are what the page came over, so they work.
    next.verified = atHome && sameWiFi;
    settings = next;
    settings.save();
    String html = "<p>The frame will draw your birds in about a minute.</p>";
    if (!next.verified) {
      html = "<p>The frame is joining <b>" + escapeHtml(settings.ssid) +
             "</b> and will draw your birds in about a minute.</p><p>If the setup screen comes back, the Wi-Fi password "
             "was not accepted: join <b>Avian Frame</b> again and re-enter it.</p>";
    }
    if (!atHome) {
      html += String("<p>To change anything later, press the button on the back. Once the picture has changed, open <b>") +
              HOME_NAME + ".local</b> on a phone on the same Wi-Fi.</p>";
    }
    server.send(200, "text/html", messagePage("Saved", html));
    saved = true;
  }
};

}  // namespace

void runPortal(Settings &settings, const PageHooks &frame) {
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
  Pages pages(settings, frame, false, networks);
  pages.server.onNotFound([&] {
    pages.server.sendHeader("Location", "http://" + address.toString() + "/");
    pages.server.send(302, "text/plain", "");
  });
  pages.server.begin();
  Serial.printf("setup page on Wi-Fi \"%s\", http://%s/\n", NETWORK, address.toString().c_str());
  while (millis() - pages.lastVisit < IDLE_TIMEOUT_MS) {
    dns.processNextRequest();
    pages.step();
    delay(2);
  }
  pages.server.stop();
  dns.stop();
  WiFi.softAPdisconnect(true);
}

bool runAtHome(Settings &settings, const PageHooks &frame) {
  if (MDNS.begin(HOME_NAME)) MDNS.addService("http", "tcp", 80);
  Pages pages(settings, frame, true);
  pages.server.begin();
  Serial.printf("page at http://%s.local/ and http://%s/\n", HOME_NAME, WiFi.localIP().toString().c_str());
  bool pressed = false;
  while (!pressed && !pages.redraw && WiFi.status() == WL_CONNECTED &&
         (frame.stay() || millis() - pages.lastVisit < (pages.visited ? LAST_VISIT_MS : NO_VISIT_MS))) {
    pages.step();
    pressed = frame.pressed();
    delay(10);
  }
  if (pages.redraw) delay(500);  // until the answer has gone out
  pages.server.stop();
  MDNS.end();
  return pressed || pages.redraw;
}
