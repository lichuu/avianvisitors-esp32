// AvianVisitors e-ink frame, standalone: everything on a XIAO ESP32-S3 Plus.
//
// Wake, ask BirdWeather which birds are being heard nearby, and if they have
// changed, compose the collage from the asset pack in flash and redraw the
// panel; then deep sleep. Upstream's refresh rules apply (frame/display.py):
// redraw on change or a daily heal, never in quiet hours, and keep the last
// good picture through any failure. Setup is a page the frame serves on its
// own Wi-Fi network: shown on first power-up, and again when the button on
// the back is held. A short press of that button checks for birds at once.

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <collage.h>
#include <esp_partition.h>
#include <driver/rtc_io.h>
#include <esp_sntp.h>

#include "../el133uf1.h"
#include "battery.h"
#include "birds.h"
#include "portal.h"
#include "report.h"
#include "settings.h"
#include "setup_page.h"
#include "timezone.h"
#include "update.h"

// Inflating a label and decoding a JPEG both want more stack than the default 8 KB.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

namespace {

constexpr uint32_t WIFI_TIMEOUT_MS = 20000;
constexpr uint32_t DOUBLE_RESET_WINDOW_MS = 3000;
// KEY1 on the EE02 board (the button nearest the USB socket): it shorts
// GPIO 2 to ground. The cover's press-tab sits over it.
constexpr gpio_num_t BUTTON = GPIO_NUM_2;
constexpr uint32_t HOLD_FOR_SETUP_MS = 3000;
constexpr int HEAL_HOURS = 24;
// How long the frame may fail quietly before it says so on the picture.
constexpr int64_t SILENT_FAILURE_SECONDS = 3 * 24 * 3600;
constexpr time_t CLOCK_IS_SET = 1600000000;  // any time after 2020 came from the network
constexpr char SETUP_SIGNATURE[] = "setup";
constexpr char ALIGN_SIGNATURE[] = "align";
// Bump when the drawing changes, so every frame redraws once after an update.
constexpr int DRAWING_REVISION = 1;

Settings settings;
const uint8_t *pack = nullptr;

#ifdef BENCH
// The bench build (`-e bench`) is for a board on a desk with a USB cable and,
// usually, no panel. It keeps a copy of whatever it would have put on the
// glass, takes its orders from the serial port instead of sleeping, and can
// send that copy back: see bench.cpp and tools/bench.py.
constexpr bool BENCH_BUILD = true;
// These live in the clock's memory, the only RAM that survives deep sleep.
RTC_DATA_ATTR int benchWakes = 0;         // wakes from deep sleep since power-up
RTC_DATA_ATTR int benchWakeCause = 0;
RTC_DATA_ATTR int64_t benchSleptAt = 0, benchWokeAt = 0;
uint8_t *benchFrame = nullptr;   // the last picture sent to the panel
bool benchPanel = false;         // also drive a real panel
[[noreturn]] void benchConsole();
#else
constexpr bool BENCH_BUILD = false;
#endif

uint32_t sleepSeconds();

void reallySleep() {
  uint32_t seconds = sleepSeconds();
#ifdef BENCH
  benchSleptAt = time(nullptr);
#endif
  Serial.printf("sleeping %lu min\n", (unsigned long)(seconds + 59) / 60);
  Serial.flush();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  el133uf1::powerDown();
  // The button wakes the frame too. Its pull-up has to stay on while asleep.
  rtc_gpio_pullup_en(BUTTON);
  rtc_gpio_pulldown_dis(BUTTON);
  esp_sleep_enable_ext0_wakeup(BUTTON, 0);
  esp_sleep_enable_timer_wakeup(uint64_t(seconds) * 1000000ULL);
  esp_deep_sleep_start();
}

void deepSleep() {
#ifdef BENCH
  benchConsole();
#else
  reallySleep();
#endif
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

// True if the button is still down after HOLD_FOR_SETUP_MS: a request for
// the setup page rather than a refresh.
bool buttonHeld() {
  rtc_gpio_deinit(BUTTON);
  pinMode(BUTTON, INPUT_PULLUP);
  uint32_t start = millis();
  while (digitalRead(BUTTON) == LOW) {
    if (millis() - start >= HOLD_FOR_SETUP_MS) return true;
    delay(10);
  }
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

bool clockSet() { return time(nullptr) > CLOCK_IS_SET; }

// ---- when the picture may change ---------------------------------------------
// The owner picks how often the frame may redraw (Settings::Redraw). The two
// timed choices redraw only at set local hours.

std::vector<int> redrawHours() {
  if (settings.redrawMode == Settings::THREE_A_DAY) return {7, 12, 18};
  if (settings.redrawMode == Settings::ONCE_A_DAY) return {settings.redrawHour};
  return {};
}

// The set hour nearest `now`: the latest one not after it, or the first one after it.
time_t redrawTime(time_t now, bool upcoming) {
  time_t best = 0;
  tm local;
  localtime_r(&now, &local);
  for (int day = -1; day <= 1; day++) {
    for (int hour : redrawHours()) {
      tm at = local;
      at.tm_mday += day;
      at.tm_hour = hour;
      at.tm_min = at.tm_sec = 0;
      at.tm_isdst = -1;
      time_t when = mktime(&at);
      if (upcoming ? (when > now && (!best || when < best)) : (when <= now && when > best)) best = when;
    }
  }
  return best;
}

// True if the owner's choice allows a redraw now. Without a clock it always
// does: a frame that has never been online has nothing better to go on.
bool redrawAllowed() {
  if (settings.redrawMode == Settings::ON_CHANGE || !clockSet()) return true;
  Preferences state;
  state.begin("state", true);
  int64_t refreshed = state.getLong64("refreshed", 0), looked = state.getLong64("looked", 0);
  time_t now = time(nullptr);
  if (settings.redrawMode == Settings::WITH_A_GAP) return now - refreshed >= int64_t(settings.redrawGapHours) * 3600;
  // A set hour counts once: after the frame has looked, it waits for the next.
  return redrawTime(now, false) > std::max(refreshed, looked);
}

// How long to sleep: the usual interval, or longer when no redraw is allowed
// before then anyway, which is most of the day and all of it kind to a battery.
uint32_t sleepSeconds() {
  uint32_t poll = uint32_t(settings.pollMinutes) * 60;
  if (settings.redrawMode == Settings::ON_CHANGE || !clockSet() || redrawAllowed()) return poll;
  time_t now = time(nullptr);
  int64_t wait;
  if (settings.redrawMode == Settings::WITH_A_GAP) {
    Preferences state;
    state.begin("state", true);
    wait = state.getLong64("refreshed", 0) + int64_t(settings.redrawGapHours) * 3600 - now;
  } else {
    wait = redrawTime(now, true) - now;
  }
  return uint32_t(std::clamp<int64_t>(wait + 20, poll, 24 * 3600));
}

// Pushes a frame and records what is now on the glass.
bool show(uint8_t *frame, const String &signature) {
  if (settings.upsideDown) rotate180(frame, collage::FRAME_BYTES);
#ifdef BENCH
  if (!benchFrame) benchFrame = static_cast<uint8_t *>(ps_malloc(collage::FRAME_BYTES));
  if (benchFrame) memcpy(benchFrame, frame, collage::FRAME_BYTES);
  if (benchPanel) {
    bool drawn = el133uf1::show(frame);
    Serial.printf("panel: %s\n", el133uf1::lastReport());
    if (!drawn) return false;
  }
#else
  if (!el133uf1::show(frame)) {
    Serial.printf("panel push failed: %s\n", el133uf1::lastReport());
    return false;
  }
#endif
  Preferences state;
  state.begin("state");
  state.putString("sig", signature);
  state.putLong64("refreshed", time(nullptr));
  return true;
}

// The rulers for lining the picture up with the mat: see collage::alignScreen.
bool showRulers() {
  uint8_t *frame = static_cast<uint8_t *>(ps_malloc(collage::FRAME_BYTES));
  bool shown = frame && collage::alignScreen(pack, frame) && show(frame, ALIGN_SIGNATURE);
  free(frame);
  return shown;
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
  runPortal(settings, [] { showRulers(); });  // restarts if the owner saves
}

// True if the picture should carry the "battery low" line. A frame on a cable
// with no battery reads as no battery, and never does.
int lowDecided = -1;   // decided once per run: the radio pulls the voltage down
bool lowBattery() {
  int &decided = lowDecided;
  if (decided < 0) {
    int mv = battery::millivolts();
    Preferences state;
    state.begin("state", true);
    bool showing = state.getBool("lowShown", false);
    decided = mv && battery::percent(mv) < (showing ? battery::RECOVERED_PERCENT : battery::LOW_PERCENT);
  }
  return decided;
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
      (settings.upsideDown ? "u" : "-") + (settings.mat ? "m" : "-") + (lowBattery() ? "b" : "-") + (settings.matCheck ? "c" : "-") +
      (settings.aligned() ? String(settings.matLeft) + "," + settings.matRight + "," + settings.matTop + "," + settings.matBottom : String()));
  // The artwork too: a new pack redraws the same birds in it.
  char art[33];
  for (int i = 0; i < 16; i++) snprintf(art + i * 2, 3, "%02x", collage::packId(pack)[i]);
  mix(art);
  for (const String &part : parts) mix(part);
  char hex[17];
  snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(hash));
  return hex;
}

bool quietNow() {
  if (!clockSet() || settings.quietStart == settings.quietEnd) return false;
  time_t now = time(nullptr);
  int hour = localtime(&now)->tm_hour, s = settings.quietStart, e = settings.quietEnd;
  return s < e ? (hour >= s && hour < e) : (hour >= s || hour < e);
}

// The picture as one line per bird ("Genus species=count"), so the same
// picture can be drawn again later with a different footer.
String listOf(const std::vector<Sighting> &birds) {
  String text;
  for (const Sighting &b : birds) text += b.sci + "=" + b.count + "\n";
  return text;
}

std::vector<Sighting> birdsFrom(const String &text) {
  std::vector<Sighting> birds;
  for (int at = 0; at < int(text.length());) {
    int end = text.indexOf('\n', at), eq = text.indexOf('=', at);
    if (end < 0) end = text.length();
    if (eq > at && eq < end) birds.push_back({text.substring(at, eq), uint32_t(text.substring(eq + 1, end).toInt())});
    at = end + 1;
  }
  return birds;
}

// Composes and pushes a collage with `footer` under it.
bool draw(const std::vector<Sighting> &birds, uint32_t seed, const String &footer, const String &signature) {
  WiFi.disconnect(true);  // the radio is not needed from here, and rendering wants the memory
  WiFi.mode(WIFI_OFF);
  std::vector<collage::Bird> list;
  for (const Sighting &b : birds) list.push_back({b.sci.c_str(), b.count});
  collage::Options options;
  options.names = settings.names;
  options.eyebrow = settings.eyebrow;
  if (settings.mat && settings.aligned()) {
    options.behindMat(settings.matLeft, settings.matRight, settings.matTop, settings.matBottom);
    options.outline = settings.matCheck;
  } else if (settings.mat) {
    options.behindA5Mat();
  }
  options.seed = seed;
  options.footer = footer.c_str();
  uint8_t *frame = static_cast<uint8_t *>(ps_malloc(collage::FRAME_BYTES));
  uint32_t began = millis();
  if (!frame || collage::render(pack, list.data(), list.size(), options, frame) < 0) {
    Serial.println("render failed: out of memory");
    free(frame);
    return false;
  }
  Serial.printf("rendered in %lu ms\n", millis() - began);
  bool shown = show(frame, signature);
  free(frame);
  if (shown && options.outline) {
    // The outline is for one look. The signature no longer matches, so the
    // next redraw the schedule allows draws the picture without it.
    settings.matCheck = false;
    settings.save();
  }
  return shown;
}

// A frame that cannot reach its birds keeps its last picture. After a few
// days of that, it redraws the same picture once with a line saying so, or
// its owner would never know to look.
void noteFailure(bool wifi) {
  Preferences state;
  state.begin("state");
  time_t now = time(nullptr);
  int64_t since = state.getLong64("failSince", 0);
  int failures = state.getInt("failures", 0) + 1;
  state.putInt("failures", failures);
  if (!since && clockSet()) state.putLong64("failSince", since = now);
  // Without a clock (never online since power-up), count wakes instead.
  int64_t failing = since ? now - since : int64_t(failures) * settings.pollMinutes * 60;
  String last = state.getString("birds", "");
  if (failing < SILENT_FAILURE_SECONDS || state.getBool("noted", false) || !last.length() || quietNow()) return;

  String when;
  if (since) {
    char day[16];
    time_t start = since;
    strftime(day, sizeof day, " since %A", localtime(&start));
    when = day;
  }
  String footer = wifi ? "Offline" + when + ". Hold the back button to reconnect."
                       : "No word from BirdWeather" + when + ".";
  String signature = state.getString("sig", "");
  uint32_t seed = state.getUInt("seed", 1);
  state.end();
  Serial.println(footer);
  if (draw(birdsFrom(last), seed, footer, signature)) {
    state.begin("state");
    state.putBool("noted", true);
  }
}

// Joins the saved network and asks the network for the time.
bool connect(bool &networkTime) {
  WiFi.mode(WIFI_STA);
  // A home with several access points: join the one heard best, not the first found.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  WiFi.begin(settings.ssid.c_str(), settings.password.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_TIMEOUT_MS) delay(100);
  if (WiFi.status() != WL_CONNECTED) return false;
  // The clock keeps running through deep sleep, so a failed sync is survivable.
  // sntp is started directly: configTime() would reset the time zone to UTC.
  // Its settings may only be touched while it is stopped; a second connect
  // in one power-up (the bench does this) finds it already running.
  if (!sntp_enabled()) {
    sntp_setoperatingmode(SNTP_OPMODE_POLL);
    sntp_setservername(0, "pool.ntp.org");
    sntp_setservername(1, "time.nist.gov");
    sntp_init();
  }
  uint32_t asked = millis();
  while (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED && millis() - asked < 10000) delay(100);
  networkTime = sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED || clockSet();
  return true;
}

// Says what this wake came to, on the console and in the next report.
void finish(const String &what) {
  Serial.println(what);
  report::outcome(what);
}

// `redraw` draws the picture even if the birds have not changed, so a press
// of the button always shows that something happened.
void run(bool redraw) {
  lowDecided = -1;
  {
    // The battery note appearing or going is worth a redraw whatever the schedule says.
    Preferences state;
    state.begin("state", true);
    if (lowBattery() != state.getBool("lowShown", false)) redraw = true;
  }
  if (!redraw && !redrawAllowed()) {
    finish("not time to redraw yet; skip");
    return;
  }
  bool networkTime = false;
  if (!connect(networkTime)) {
    finish("wifi: could not connect");
    // Details that have never worked are most likely a mistyped password.
    if (!settings.verified && !BENCH_BUILD) setupMode();
    else noteFailure(true);
    return;
  }
  if (!settings.verified) {
    settings.verified = true;
    settings.save();
  }
  if (clockSet()) checkForUpdate(pack, settings.art.c_str());  // restarts if it installs anything

  std::vector<Sighting> birds;
  if (!fetchBirds(settings, pack, birds)) {
    finish("bird lookup failed");
    noteFailure(false);
    return;
  }
  resolveTimezone(settings, postalState());
  String signature = signatureOf(birds);
  Preferences state;
  state.begin("state");
  state.putLong64("failSince", 0);
  state.putInt("failures", 0);
  if (clockSet()) state.putLong64("looked", time(nullptr));
  // A picture carrying the offline note is stale the moment the frame is back.
  bool changed = redraw || signature != state.getString("sig", "") || state.getBool("noted", false);
  bool healDue = clockSet() && time(nullptr) - state.getLong64("refreshed", 0) >= HEAL_HOURS * 3600;
  if (quietNow() && !redraw) {
    finish("quiet hours; skip");
    return;
  }
  if (!changed && !healDue) {
    finish("no change; skip");
    return;
  }
  Serial.printf("refresh: %s, %u birds\n", changed ? "changed" : "heal", unsigned(birds.size()));
  uint32_t seed = esp_random();
  String footer;
  if (clockSet()) {
    char date[24];
    time_t now = time(nullptr);
    strftime(date, sizeof date, "as of %b %e", localtime(&now));
    footer = date;
    footer.replace("  ", " ");  // %e pads single-digit days
  }
  bool low = lowBattery();
  if (low) footer += footer.length() ? ". Battery low: plug the cable in underneath." : "Battery low: plug the cable in underneath.";
  state.putString("birds", listOf(birds));
  state.putUInt("seed", seed);
  state.putBool("noted", false);
  state.end();
  if (draw(birds, seed, footer, signature)) {
    finish("panel updated");
    state.begin("state");
    state.putBool("lowShown", low);
  } else {
    finish(String("drawing failed; panel: ") + el133uf1::lastReport());
  }
}

// Tell the report server, if this build has one, how the wake went. A wake
// that stayed offline goes online for it only on the bench or after an update.
void sendReport(const char *event, bool goOnline) {
  if (!report::enabled() || !settings.complete()) return;
  if (WiFi.status() != WL_CONNECTED) {
    bool networkTime;
    if (!goOnline || !connect(networkTime)) return;
  }
  report::send(event);
}

#ifdef BENCH
#include "bench.inc"
#endif

}  // namespace

void setup() {
  Serial.begin(115200);
  settings.load();
  restoreTimezone();
  if (settings.timezone != "auto") {  // the owner's choice does not wait for a successful lookup
    setenv("TZ", settings.timezone.c_str(), 1);
    tzset();
  }
  pack = mapPack();
  bool newFirmware = report::firmwareChanged();
#ifdef BENCH
  benchNoteFirmware();
  // On the bench nothing happens until it is asked for, except after the
  // console's `sleep`: that wake runs as a real one would, then comes back here.
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_UNDEFINED) {
    // A board that has just updated itself says so, even with no cable to ask it.
    if (newFirmware) sendReport("new firmware", true);
    benchConsole();
  }
  benchWakes++;
  benchWakeCause = esp_sleep_get_wakeup_cause();
  benchWokeAt = time(nullptr);
  Serial.printf("woke from deep sleep (cause %d)\n", benchWakeCause);
#endif
  if (!pack) {
    Serial.println("no asset pack in flash: run `platformio run -e standalone -t uploadassets`");
    // An interrupted artwork update leaves the frame here; fetch it again.
    bool networkTime;
    if (settings.complete() && connect(networkTime)) checkForUpdate(nullptr, settings.art.c_str());
    deepSleep();
  }
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  bool pressed = cause == ESP_SLEEP_WAKEUP_EXT0;
  bool powerUp = cause != ESP_SLEEP_WAKEUP_TIMER && !pressed;
  // The button is also read at power-up, and two quick resets still work for
  // a frame whose cover is off.
  bool held = buttonHeld();
  if (held || (powerUp && doubleReset()) || !settings.complete()) setupMode();
  if (settings.complete()) run(pressed);
  sendReport(newFirmware ? "new firmware" : "wake", BENCH_BUILD || newFirmware);
  deepSleep();
}

void loop() {}
