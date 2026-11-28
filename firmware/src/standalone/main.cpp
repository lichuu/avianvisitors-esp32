// AvianVisitors e-ink frame, standalone: everything on a XIAO ESP32-S3 Plus.
//
// Wake, ask BirdWeather which birds are being heard nearby, and if they have
// changed, compose the collage from the asset pack in flash and redraw the
// panel; then deep sleep. Upstream's refresh rules apply (frame/display.py):
// redraw on change or a daily heal, never in quiet hours, and keep the last
// good picture through any failure. Setup is a page the frame serves on its
// own Wi-Fi network: shown on first power-up, and again after a double press
// of reset.

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <collage.h>
#include <esp_partition.h>

#include "../el133uf1.h"
#include "birds.h"
#include "portal.h"
#include "settings.h"
#include "update.h"

// Inflating a label and decoding a JPEG both want more stack than the default 8 KB.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

namespace {

constexpr uint32_t WIFI_TIMEOUT_MS = 20000;
constexpr uint32_t DOUBLE_RESET_WINDOW_MS = 3000;
constexpr int HEAL_HOURS = 24;
constexpr char SETUP_SIGNATURE[] = "setup";
// Bump when the drawing changes, so every frame redraws once after an update.
constexpr int DRAWING_REVISION = 1;

Settings settings;
const uint8_t *pack = nullptr;

void deepSleep() {
  Serial.printf("sleeping %d min\n", settings.pollMinutes);
  Serial.flush();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  esp_sleep_enable_timer_wakeup(uint64_t(settings.pollMinutes) * 60 * 1000000ULL);
  esp_deep_sleep_start();
}

const uint8_t *mapPack() {
  const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "assets");
  const void *data = nullptr;
  spi_flash_mmap_handle_t handle;
  if (!part || esp_partition_mmap(part, 0, part->size, SPI_FLASH_MMAP_DATA, &data, &handle) != ESP_OK) return nullptr;
  const uint8_t *bytes = static_cast<const uint8_t *>(data);
  return collage::validPack(bytes, part->size) ? bytes : nullptr;
}

// A second reset within a few seconds of the first asks for the setup page.
// Reset clears RAM, so the first press has to leave its mark in flash.
bool doubleReset() {
  Preferences boot;
  boot.begin("boot");
  if (boot.getBool("armed", false)) {
    boot.putBool("armed", false);
    return true;
  }
  boot.putBool("armed", true);
  delay(DOUBLE_RESET_WINDOW_MS);
  boot.putBool("armed", false);
  return false;
}

void rotate180(uint8_t *pixels, size_t len) {
  auto swapNibbles = [](uint8_t b) -> uint8_t { return b << 4 | b >> 4; };
  for (size_t i = 0, j = len - 1; i < j; i++, j--) {
    uint8_t first = pixels[i];
    pixels[i] = swapNibbles(pixels[j]);
    pixels[j] = swapNibbles(first);
  }
}

// Pushes a frame and records what is now on the glass.
bool show(uint8_t *frame, const String &signature) {
  if (settings.upsideDown) rotate180(frame, collage::FRAME_BYTES);
  if (!el133uf1::show(frame)) {
    Serial.println("panel push failed");
    return false;
  }
  Preferences state;
  state.begin("state");
  state.putString("sig", signature);
  state.putLong64("refreshed", time(nullptr));
  return true;
}

void setupMode() {
  Preferences state;
  state.begin("state");
  bool showing = state.getString("sig", "") == SETUP_SIGNATURE;
  state.end();
  if (!showing) {
    uint8_t *frame = static_cast<uint8_t *>(ps_malloc(collage::FRAME_BYTES));
    if (frame && collage::setupScreen(pack, frame)) show(frame, SETUP_SIGNATURE);
    free(frame);
  }
  runPortal(settings);  // restarts if the owner saves
}

// Upstream's signature: the species set plus a coarse bracket of each count,
// so the panel redraws when the picture would differ, not on every new call.
String signatureOf(const std::vector<Sighting> &birds) {
  std::vector<String> parts;
  for (const Sighting &b : birds) {
    int bracket = 0;
    for (uint32_t edge : {1u, 2u, 5u, 15u, 40u, 100u, 300u, 1000u}) bracket += b.count > edge;
    parts.push_back(b.sci + ":" + bracket);
  }
  std::sort(parts.begin(), parts.end());
  uint64_t hash = 0xCBF29CE484222325ULL;  // FNV-1a
  auto mix = [&](const String &text) {
    for (char c : text) hash = (hash ^ uint8_t(c)) * 0x100000001B3ULL;
    hash = (hash ^ 0xFF) * 0x100000001B3ULL;
  };
  mix(String(DRAWING_REVISION) + (settings.names ? "n" : "-") + (settings.eyebrow ? "e" : "-") +
      (settings.upsideDown ? "u" : "-"));
  for (const String &part : parts) mix(part);
  char hex[17];
  snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(hash));
  return hex;
}

bool quietNow(bool clockSet) {
  if (!clockSet || settings.quietStart == settings.quietEnd) return false;
  time_t now = time(nullptr);
  int hour = localtime(&now)->tm_hour, s = settings.quietStart, e = settings.quietEnd;
  return s < e ? (hour >= s && hour < e) : (hour >= s || hour < e);
}

// Joins the saved network and sets the clock. Returns whether the clock is set.
bool connect(bool &clockSet) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(settings.ssid.c_str(), settings.password.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_TIMEOUT_MS) delay(100);
  if (WiFi.status() != WL_CONNECTED) return false;
  configTzTime(settings.timezone.c_str(), "pool.ntp.org", "time.nist.gov");
  struct tm local;
  clockSet = getLocalTime(&local, 10000);
  return true;
}

void run() {
  bool clockSet = false;
  if (!connect(clockSet)) {
    Serial.println("wifi: could not connect");
    // Details that have never worked are most likely a mistyped password.
    if (!settings.verified) setupMode();
    return;
  }
  if (!settings.verified) {
    settings.verified = true;
    settings.save();
  }
  if (clockSet) checkForUpdate(pack);  // restarts if it installs anything

  std::vector<Sighting> birds;
  if (!fetchBirds(settings, pack, birds)) {
    Serial.println("bird lookup failed");
    return;
  }
  String signature = signatureOf(birds);
  Preferences state;
  state.begin("state", true);
  bool changed = signature != state.getString("sig", "");
  bool healDue = clockSet && time(nullptr) - state.getLong64("refreshed", 0) >= HEAL_HOURS * 3600;
  state.end();
  if (quietNow(clockSet)) {
    Serial.println("quiet hours; skip");
    return;
  }
  if (!changed && !healDue) {
    Serial.println("no change; skip");
    return;
  }
  Serial.printf("refresh: %s, %u birds\n", changed ? "changed" : "heal", unsigned(birds.size()));
  uint32_t seed = esp_random();
  WiFi.disconnect(true);  // the radio is not needed from here, and rendering wants the memory
  WiFi.mode(WIFI_OFF);

  std::vector<collage::Bird> list;
  for (const Sighting &b : birds) list.push_back({b.sci.c_str(), b.count});
  collage::Options options;
  options.names = settings.names;
  options.eyebrow = settings.eyebrow;
  options.seed = seed;
  uint8_t *frame = static_cast<uint8_t *>(ps_malloc(collage::FRAME_BYTES));
  uint32_t began = millis();
  if (!frame || collage::render(pack, list.data(), list.size(), options, frame) < 0) {
    Serial.println("render failed: out of memory");
    return;
  }
  Serial.printf("rendered in %lu ms\n", millis() - began);
  if (show(frame, signature)) Serial.println("panel updated");
}

}  // namespace

void setup() {
  Serial.begin(115200);
  settings.load();
  pack = mapPack();
  if (!pack) {
    Serial.println("no asset pack in flash: run `platformio run -e standalone -t uploadassets`");
    // An interrupted artwork update leaves the frame here; fetch it again.
    bool clockSet;
    if (settings.complete() && connect(clockSet)) checkForUpdate(nullptr);
    deepSleep();
  }
  bool woke = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
  if ((!woke && doubleReset()) || !settings.complete()) setupMode();
  if (settings.complete()) run();
  deepSleep();
}

void loop() {}
