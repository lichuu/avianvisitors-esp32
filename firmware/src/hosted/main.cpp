// AvianVisitors e-ink frame on a XIAO ESP32-S3.
//
// The ESP32 half of upstream's frame/display.py: wake, ask the render host
// whether the birds changed, redraw the panel only if they did (or a heal is
// due, and it is not quiet hours), and go back to deep sleep. Any failure
// leaves the last good image on the glass and the saved state untouched.

#include <Arduino.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "config.h"
#include "../el133uf1.h"

namespace {

constexpr uint32_t DEFAULT_POLL_SECONDS = 900;
constexpr uint32_t WIFI_TIMEOUT_MS = 20000;
constexpr uint32_t DOWNLOAD_TIMEOUT_MS = 60000;

// Survives deep sleep, so a wake that cannot reach the host keeps its cadence.
RTC_DATA_ATTR uint32_t pollSeconds = DEFAULT_POLL_SECONDS;

struct Meta {
  String sig;
  uint32_t crc = 0;
  size_t size = 0;
  int64_t now = 0;
  bool quiet = false;
  int64_t healHours = 24;
  int rotate = 90;
  String firmware;  // md5 of the build the host wants running; empty for none
};

void sleepUntilNextPoll() {
  Serial.printf("sleeping %us\n", pollSeconds);
  Serial.flush();
  WiFi.disconnect(true);
  el133uf1::powerDown();
  esp_sleep_enable_timer_wakeup(uint64_t(pollSeconds) * 1000000ULL);
  esp_deep_sleep_start();
}

bool connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > WIFI_TIMEOUT_MS) return false;
    delay(100);
  }
  return true;
}

// The host is trusted by address; https is accepted but not verified.
bool beginRequest(HTTPClient &http, WiFiClient &plain, WiFiClientSecure &tls, const String &path) {
  String url = String(BIRDFRAME_URL) + path;
  http.setTimeout(15000);
  if (url.startsWith("https://")) {
    tls.setInsecure();
    return http.begin(tls, url);
  }
  return http.begin(plain, url);
}

bool fetchMeta(Meta &meta) {
  WiFiClient plain;
  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginRequest(http, plain, tls, "/meta?fw=" + ESP.getSketchMD5())) return false;
  int status = http.GET();
  if (status != HTTP_CODE_OK) {
    Serial.printf("meta: HTTP %d\n", status);
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();

  int at = 0;
  while (at < int(body.length())) {
    int end = body.indexOf('\n', at);
    if (end < 0) end = body.length();
    int eq = body.indexOf('=', at);
    if (eq > at && eq < end) {
      String key = body.substring(at, eq), value = body.substring(eq + 1, end);
      if (key == "sig") meta.sig = value;
      else if (key == "crc") meta.crc = strtoul(value.c_str(), nullptr, 16);
      else if (key == "size") meta.size = strtoul(value.c_str(), nullptr, 10);
      else if (key == "now") meta.now = strtoll(value.c_str(), nullptr, 10);
      else if (key == "quiet") meta.quiet = value == "1";
      else if (key == "heal_hours") meta.healHours = strtoll(value.c_str(), nullptr, 10);
      else if (key == "rotate") meta.rotate = value.toInt();
      else if (key == "fw") meta.firmware = value;
      else if (key == "poll") pollSeconds = constrain(strtoul(value.c_str(), nullptr, 10), 60UL, 86400UL);
    }
    at = end + 1;
  }
  return meta.sig.length() > 0 && meta.now > 0;
}

uint32_t crc32(const uint8_t *data, size_t len) {
  static const uint32_t table[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC,
                                     0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
                                     0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
                                     0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < len; i++) {
    crc = table[(crc ^ data[i]) & 0x0F] ^ (crc >> 4);
    crc = table[(crc ^ (data[i] >> 4)) & 0x0F] ^ (crc >> 4);
  }
  return ~crc;
}

bool fetchFrame(const Meta &meta, uint8_t *pixels) {
  if (meta.size != el133uf1::FRAME_BYTES) {
    Serial.printf("frame: host serves %u bytes, this panel needs %u\n", unsigned(meta.size),
                  unsigned(el133uf1::FRAME_BYTES));
    return false;
  }
  WiFiClient plain;
  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginRequest(http, plain, tls, "/frame.bin?sig=" + meta.sig)) return false;
  int status = http.GET();
  if (status != HTTP_CODE_OK || http.getSize() != int(meta.size)) {
    Serial.printf("frame: HTTP %d, %d bytes\n", status, http.getSize());
    http.end();
    return false;
  }
  WiFiClient *stream = http.getStreamPtr();
  size_t got = 0;
  uint32_t start = millis();
  while (got < meta.size && millis() - start < DOWNLOAD_TIMEOUT_MS) {
    int n = stream->read(pixels + got, meta.size - got);
    if (n > 0) got += n;
    else if (!stream->connected() && !stream->available()) break;
    else delay(1);
  }
  http.end();
  if (got != meta.size || crc32(pixels, got) != meta.crc) {
    Serial.printf("frame: incomplete or corrupt (%u bytes)\n", unsigned(got));
    return false;
  }
  return true;
}

// Installs the host's build and reboots into it. Each build is tried once, so
// one that fails to install, or whose md5 never matches, cannot loop.
void updateFirmware(const Meta &meta, Preferences &state) {
  if (meta.firmware.isEmpty() || meta.firmware == ESP.getSketchMD5() ||
      meta.firmware == state.getString("ota_tried", "")) {
    return;
  }
  Serial.printf("firmware: installing %s\n", meta.firmware.c_str());
  state.putString("ota_tried", meta.firmware);
  String url = String(BIRDFRAME_URL) + "/firmware.bin";
  WiFiClient plain;
  WiFiClientSecure tls;
  tls.setInsecure();
  // The host sends x-MD5, which the updater verifies before switching slots.
  HTTPUpdateResult result = url.startsWith("https://") ? httpUpdate.update(tls, url)
                                                       : httpUpdate.update(plain, url);
  if (result != HTTP_UPDATE_OK) {
    Serial.printf("firmware: %s\n", httpUpdate.getLastErrorString().c_str());
  }
}

// Upstream's rotate = 270: the frame hangs the other way up.
void rotate180(uint8_t *pixels, size_t len) {
  auto swapNibbles = [](uint8_t b) -> uint8_t { return b << 4 | b >> 4; };
  for (size_t i = 0, j = len - 1; i < j; i++, j--) {
    uint8_t first = pixels[i];
    pixels[i] = swapNibbles(pixels[j]);
    pixels[j] = swapNibbles(first);
  }
}

void run() {
  if (!connectWifi()) {
    Serial.println("wifi: could not connect");
    return;
  }
  Meta meta;
  if (!fetchMeta(meta)) {
    Serial.println("meta: fetch failed");
    return;
  }

  Preferences state;
  state.begin("birdframe");
  updateFirmware(meta, state);
  bool changed = meta.sig != state.getString("sig", "");
  bool healDue = meta.now - state.getLong64("refreshed", 0) >= meta.healHours * 3600;
  if (meta.quiet) {
    Serial.println("quiet hours; skip");
    return;
  }
  if (!changed && !healDue) {
    Serial.println("no change; skip");
    return;
  }
  Serial.printf("refresh: %s\n", changed ? "changed" : "heal");

  uint8_t *pixels = static_cast<uint8_t *>(ps_malloc(el133uf1::FRAME_BYTES));
  if (!pixels) {
    Serial.println("no PSRAM for the frame buffer");
    return;
  }
  if (!fetchFrame(meta, pixels)) return;
  WiFi.disconnect(true);  // the radio is not needed while the panel refreshes
  if (meta.rotate == 270) rotate180(pixels, el133uf1::FRAME_BYTES);
  if (!el133uf1::show(pixels)) {
    Serial.println("panel push failed");
    return;
  }
  state.putString("sig", meta.sig);
  state.putLong64("refreshed", meta.now);
  Serial.println("panel updated");
}

}  // namespace

void setup() {
  Serial.begin(115200);
  run();
  sleepUntilNextPoll();
}

void loop() {}
