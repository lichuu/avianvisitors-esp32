#include "report.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <time.h>

#include "../el133uf1.h"
#include "battery.h"

namespace report {
namespace {

String address;
String lastOutcome;
bool onCharger = false;
String previousFirmware;
bool changed = false;

const char *wakeName() {
  switch (esp_sleep_get_wakeup_cause()) {
    case ESP_SLEEP_WAKEUP_TIMER: return "timer";
    case ESP_SLEEP_WAKEUP_EXT0: return "button";
    case ESP_SLEEP_WAKEUP_UNDEFINED: return "power-up";
    default: return "other";
  }
}

const char *resetName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_SW: return "restart";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout";
    default: return "other";
  }
}

String deviceId() {
  String mac = WiFi.macAddress();
  mac.replace(":", "");
  mac.toLowerCase();
  return mac;
}

}  // namespace

void sendTo(const String &url) {
  address = url;
#ifdef REPORT_URL
  if (!address.length()) address = REPORT_URL;
#endif
}

bool enabled() { return address.length(); }

void charging(bool on) { onCharger = on; }

void outcome(const String &what) { lastOutcome = what; }

bool firmwareChanged() {
  // Hashing the firmware reads all of it from flash: not worth doing on every
  // wake of a frame that reports to nobody.
  if (!enabled()) return false;
  Preferences note;
  note.begin("report", true);
  previousFirmware = note.getString("md5", "");
  note.end();
  changed = previousFirmware != ESP.getSketchMD5();
  return changed;
}

void granted(int wish, const String &error) {
  Preferences note;
  note.begin("report");
  note.putInt("wish", wish);
  if (error.length()) lastOutcome = "refused: " + error;
}

bool send(const char *event, int size, String *answer) {
  if (!enabled() || WiFi.status() != WL_CONNECTED) return false;
  JsonDocument doc;
  doc["device"] = deviceId();
  doc["event"] = event;
#ifdef BENCH
#ifdef BUILD_TAG
  doc["build"] = String("bench '") + BUILD_TAG + "'";
#else
  doc["build"] = "bench";
#endif
#else
  doc["build"] = "standalone";
#endif
  doc["firmware"] = ESP.getSketchMD5();
  if (changed && previousFirmware.length()) doc["previous"] = previousFirmware;
  int mv = battery::millivolts();
  if (mv) {
    doc["battery_mv"] = mv;
    doc["battery_pct"] = battery::percent(mv);
  }
  doc["usb"] = bool(Serial);
  doc["charging"] = onCharger;
  doc["rssi"] = WiFi.RSSI();
  doc["channel"] = WiFi.channel();
  doc["wake"] = wakeName();
  doc["reset"] = resetName();
  doc["awake_ms"] = millis();
  doc["heap"] = ESP.getFreeHeap();
  doc["psram"] = ESP.getFreePsram();
  doc["size"] = size;
  if (lastOutcome.length()) doc["outcome"] = lastOutcome;
  const char *panel = el133uf1::lastReport();
  if (panel && *panel) doc["panel"] = panel;
  {
    Preferences state;
    state.begin("state", true);
    doc["failures"] = state.getInt("failures", 0);
    state.end();
    state.begin("update", true);
    if (state.isKey("tries")) doc["update_tries"] = state.getInt("tries", 0);
    state.end();
    state.begin("report", true);
    if (state.isKey("wish")) doc["wish"] = state.getInt("wish", 0);
    state.end();
  }
  time_t now = time(nullptr);
  if (now > 1700000000) doc["clock"] = int64_t(now);
  String body;
  serializeJson(doc, body);

  WiFiClientSecure tls;  // nothing in a report is secret, so the certificate is not checked
  WiFiClient plain;
  tls.setInsecure();
  HTTPClient http;
  http.setTimeout(8000);
  bool begun = address.startsWith("https:") ? http.begin(tls, address) : http.begin(plain, address);
  int code = -1;
  if (begun) {
    http.addHeader("Content-Type", "application/json");
    code = http.POST(body);
    if (code == 200 && answer && http.getSize() <= 2048) *answer = http.getString();
    http.end();
  }
  Serial.printf("report: %s sent, server said %d\n", event, code);
  // The new firmware is noted only once a report has said so: a first boot
  // that could not get through tries again on the next wake.
  if (code == 200 && changed) {
    Preferences note;
    note.begin("report");
    note.putString("md5", ESP.getSketchMD5());
    note.end();
  }
  return code == 200;
}

}  // namespace report
