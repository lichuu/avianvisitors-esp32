#include "report.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <time.h>

#include <string>
#include <utility>
#include <vector>

#include "../el133uf1.h"
#include "metrics.h"

namespace report {
namespace {

String address, prometheus;
String lastOutcome;
int batteryMv = 0, batteryLevel = -1;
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

// How an address has been answering. One that has been silent five times in a
// row is tried once a day, so that a frame taken to another home does not
// spend its battery on it.
struct Line {
  uint32_t address;  // a hash of it: another address starts afresh
  int silent;        // tries in a row without an answer
  int said;          // the last HTTP status, less than zero for no answer
  int64_t nextTry;
};
RTC_DATA_ATTR Line reportLine, prometheusLine;
constexpr int SILENT_TRIES = 5;

// Posts `body` and returns the HTTP status, less than zero for no answer, or
// 0 if this is not the time to try.
int post(Line &line, const String &url, const std::string &body, std::initializer_list<std::pair<const char *, const char *>> headers,
         String *answer = nullptr) {
  uint32_t hash = 5381;
  for (char c : url) hash = hash * 33 ^ uint8_t(c);
  if (line.address != hash) line = {hash, 0, 0, 0};
  if (line.silent >= SILENT_TRIES && time(nullptr) < line.nextTry) return 0;
  WiFiClientSecure tls;  // nothing sent here is secret, so the certificate is not checked
  WiFiClient plain;
  tls.setInsecure();
  tls.setHandshakeTimeout(8);
  HTTPClient http;
  http.setTimeout(8000);
  line.said = -1;
  if (url.startsWith("https:") ? http.begin(tls, url) : http.begin(plain, url)) {
    for (const auto &header : headers) http.addHeader(header.first, header.second);
    line.said = http.POST(reinterpret_cast<uint8_t *>(const_cast<char *>(body.data())), body.size());
    if (line.said == 200 && answer && http.getSize() <= 2048) *answer = http.getString();
    http.end();
  }
  line.silent = line.said > 0 ? 0 : line.silent + 1;
  line.nextTry = time(nullptr) + 24 * 3600;
  return line.said;
}

}  // namespace

void sendTo(const String &reports, const String &metrics) {
  prometheus = metrics;
  address = reports;
#ifdef REPORT_URL
  if (!address.length()) address = REPORT_URL;
#endif
}

bool enabled() { return address.length() || prometheus.length(); }

void tryAgain() { reportLine.silent = prometheusLine.silent = 0; }

void battery(int millivolts, int percent, bool charging) {
  batteryMv = millivolts, batteryLevel = percent, onCharger = charging;
}

void outcome(const String &what) { lastOutcome = what; }

bool firmwareChanged() {
  // Hashing the firmware reads all of it from flash: not worth doing on every
  // wake of a frame that reports to nobody.
  if (!address.length()) return false;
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
  if (!address.length() || WiFi.status() != WL_CONNECTED) return false;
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
  if (batteryMv) {
    doc["battery_mv"] = batteryMv;
    doc["battery_pct"] = batteryLevel;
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
  int code = post(reportLine, address, body.c_str(), {{"Content-Type", "application/json"}}, answer);
  if (code) Serial.printf("report: %s sent, server said %d\n", event, code);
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

bool push() {
  time_t now = time(nullptr);
  if (!prometheus.length() || WiFi.status() != WL_CONNECTED || now < 1700000000) return false;
  std::vector<metrics::Reading> readings = {{"avian_frame_charging", double(onCharger)}, {"avian_frame_wifi_dbm", double(WiFi.RSSI())}};
  if (batteryMv) {
    readings.push_back({"avian_frame_battery_percent", double(batteryLevel)});
    readings.push_back({"avian_frame_battery_volts", batteryMv / 1000.0});
  }
  int code = post(prometheusLine, metrics::endpoint(prometheus.c_str()).c_str(),
                  metrics::remoteWrite(readings, {{"job", "avian-frame"}, {"instance", deviceId().c_str()}}, int64_t(now) * 1000),
                  {{"Content-Type", "application/x-protobuf"},
                   {"Content-Encoding", "snappy"},
                   {"X-Prometheus-Remote-Write-Version", "0.1.0"}});
  if (code) Serial.printf("prometheus: battery level sent, server said %d\n", code);
  return code / 100 == 2;
}

String pushProblem() {
  int said = prometheusLine.said;
  if (!prometheus.length() || !said || said / 100 == 2) return "";
  return said < 0 ? String("No answer from this address last time.") : "The server refused it last time (error " + String(said) + ").";
}

}  // namespace report
