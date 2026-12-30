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
#include <charge.h>
#include <collage.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <driver/rtc_io.h>
#include <esp_sntp.h>

#include "../el133uf1.h"
#include "adjust.h"
#include "battery.h"
#include "birds.h"
#include "portal.h"
#include "report.h"
#include "settings.h"
#include "setup_page.h"
#include "timezone.h"
#include "update.h"
#include "version.h"

// Inflating a label and decoding a JPEG both want more stack than the default 8 KB.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

// The core would otherwise approve every update the moment it starts. This
// one has to earn it: see `trial` below.
extern "C" bool verifyRollbackLater() { return true; }

namespace {

constexpr uint32_t WIFI_TIMEOUT_MS = 20000;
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
// Bump this when the drawing changes, for the picture to be drawn again after
// an update. An update that leaves it alone goes unseen.
constexpr int DRAWING_REVISION = 3;

// These live in the clock's memory, which keeps them through deep sleep and
// through the restart after an update. A power cut leaves it holding noise:
// setup() clears them unless KEPT is there to vouch for them. Change KEPT when
// these change, or an update would take the old version's for its own.
constexpr uint32_t KEPT = 0x62697264;
RTC_NOINIT_ATTR uint32_t kept;
RTC_NOINIT_ATTR charge::Watch watch;
RTC_NOINIT_ATTR int64_t dueAt;     // when the next look for birds is due
RTC_NOINIT_ATTR bool timerRanOut;  // charging stopped short of full, maybe by the charger's own timer
RTC_NOINIT_ATTR int drawnLevel;    // the battery's level on the picture now
constexpr int LEVEL_STEP = 10;     // on a charger, redraw when it has risen this much
constexpr int64_t PAUSED_NOTE_SECONDS = 12 * 3600;  // how long to go on saying that it stopped

// A frame lives in someone else's house, so an update that does not work has
// to undo itself. Until a new version has been online, been able to fetch the
// next update, and slept and woken a few times, it is on trial: a crash or a
// hang restarts the board, and the bootloader then brings the old version
// back. (Waking from deep sleep does not count as a restart.)
constexpr int TRIAL_NAPS = 3;
constexpr uint64_t TRIAL_HANG_US = 10 * 60 * 1000000ULL;  // longer than any one wake takes
RTC_NOINIT_ATTR bool trial, trialOnline;
RTC_NOINIT_ATTR int trialNaps;
esp_timer_handle_t trialTimer = nullptr;

void beginTrial() {
  esp_ota_img_states_t state;
  trial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
  trialOnline = false;
  trialNaps = 0;
}

// The setup page may be open for longer than a wake ever takes.
void restartIfHung(bool on) {
  if (!on && trialTimer) esp_timer_stop(trialTimer);
  if (!on || !trial) return;
  esp_timer_create_args_t what = {};
  what.callback = [](void *) { esp_restart(); };
  what.name = "trial";
  if (esp_timer_create(&what, &trialTimer) == ESP_OK) esp_timer_start_once(trialTimer, TRIAL_HANG_US);
}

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
bool quietNow();
bool lowBattery();

// Begins again with settings the owner has just saved. By way of a moment's
// sleep: a restart would count against a version on trial, and send it back.
[[noreturn]] void startAgain() {
  Preferences state;
  state.begin("state");
  state.putBool("drawNow", true);
  state.end();
  dueAt = 0;
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  el133uf1::powerDown();
  esp_sleep_enable_timer_wakeup(500 * 1000);
  esp_deep_sleep_start();
}

// Sleeps until the next battery reading, or the next look for birds if that
// comes first. The button wakes the frame too. A version on trial has to show
// that it can sleep and wake, so it does that often.
[[noreturn]] void nap() {
  int64_t longest = watch.settled() && !trial ? charge::AT_REST_SECONDS : charge::EVERY_SECONDS;
  int64_t left = std::clamp<int64_t>(dueAt - time(nullptr), 1, longest);
  // The button's pull-up has to stay on while asleep.
  rtc_gpio_pullup_en(BUTTON);
  rtc_gpio_pulldown_dis(BUTTON);
  esp_sleep_enable_ext0_wakeup(BUTTON, 0);
  esp_sleep_enable_timer_wakeup(uint64_t(left) * 1000000ULL);
  el133uf1::powerDown();
  esp_deep_sleep_start();
}

// Reads the battery and says whether a cable has gone in or come out.
charge::Event readBattery() {
  int mv = battery::millivolts();
  int64_t now = time(nullptr), since = watch.since;
  if (watch.suspicious(mv, now)) mv = battery::millivolts(128);
  charge::Event event = watch.take(mv, now);
  if (event == charge::STARTED) timerRanOut = false;
  if (event == charge::STOPPED) {
    // The level sags once the current stops: having said it can be unplugged, the picture does not take that back.
    timerRanOut = charge::timedOut(now - since) && std::max(battery::percent(mv), drawnLevel) < charge::ENOUGH_PERCENT;
  }
  return event;
}

int batteryLevel() {
  int mv = battery::millivolts(), level = -1;
  if (watch.charging && watch.full) level = 100;
  else if (mv) level = std::min(battery::percent(watch.cell(mv)), watch.charging ? 99 : 100);
  report::battery(mv, level, watch.charging);
  return level;
}

// The battery's level, read before the radio pulls the voltage down.
int levelAtWake = -1;

String chargingLine() {
  if (levelAtWake >= charge::ENOUGH_PERCENT) return String(levelAtWake) + "% charged. You can unplug it.";
  int hours = std::max(1L, lroundf(charge::hoursLeft(levelAtWake, settings.batteryMah)));
  return String(levelAtWake) + "%, done in about " + hours + (hours == 1 ? " hour" : " hours");
}

// The battery, for the top of the web page.
String batteryLine() {
  if (levelAtWake < 0) return "";
  if (watch.charging) return levelAtWake >= charge::ENOUGH_PERCENT ? chargingLine() : "Charging: " + chargingLine();
  return "Battery about " + String(levelAtWake) + "%" +
         (levelAtWake < battery::LOW_PERCENT ? ": low, plug the cable in underneath" : "");
}

void reallySleep() {
  uint32_t seconds = sleepSeconds();
  dueAt = time(nullptr) + seconds;
#ifdef BENCH
  benchSleptAt = time(nullptr);
#endif
  Serial.printf("sleeping %lu min\n", (unsigned long)(seconds + 59) / 60);
  Serial.flush();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  nap();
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

// The artwork to draw with today. There is room for one set, so the frame
// downloads the holiday one at its first look in the last two weeks of
// December, and the usual one again on New Year's Day.
constexpr int HOLIDAYS_FROM = 18;
const char *artNow() {
  time_t now = time(nullptr);
  tm today = *localtime(&now);
  if (clockSet() && today.tm_mon == 11 && today.tm_mday >= HOLIDAYS_FROM) {
    if (settings.holidayArt != Settings::AUTOMATIC) {
      if (settings.holidayArt.length()) return settings.holidayArt.c_str();
    } else if (!settings.art.length()) {
      return Settings::SANTA_HATS;
    }
  }
  return settings.art.c_str();
}

// On New Year's Day the picture looks back on the year before: which year that
// is, or 0 on any other day.
int yearToLookBackOn() {
  time_t now = time(nullptr);
  tm today = *localtime(&now);
  return clockSet() && today.tm_mon == 0 && today.tm_mday == 1 ? today.tm_year + 1900 - 1 : 0;
}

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

// How long to sleep: the usual interval in the day, even when no redraw is
// allowed yet, because an update or a change someone has left for the frame
// should not take hours to get to it. At night and on a low battery, until a
// redraw is allowed.
uint32_t sleepSeconds() {
  uint32_t poll = uint32_t(settings.pollMinutes) * 60;
  if (settings.redrawMode == Settings::ON_CHANGE || !clockSet() || redrawAllowed()) return poll;
  if (!quietNow() && !lowBattery()) return poll;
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
  restartIfHung(false);
  Preferences state;
  state.begin("state");
  bool showing = state.getString("sig", "") == SETUP_SIGNATURE;
  state.end();
  if (!showing) {
    uint8_t *frame = static_cast<uint8_t *>(ps_malloc(collage::FRAME_BYTES));
    if (frame && collage::setupScreen(pack, frame)) show(frame, SETUP_SIGNATURE);
    free(frame);
  }
  levelAtWake = batteryLevel();
  runPortal(settings, {batteryLine(), report::pushProblem(), [] { showRulers(); }, startAgain});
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
    decided = mv && !watch.charging && battery::percent(mv) < (showing ? battery::RECOVERED_PERCENT : battery::LOW_PERCENT);
  }
  return decided;
}

// What to draw: the birds, on New Year's Day a line with the year's totals,
// and when BirdWeather was asked.
struct Picture {
  std::vector<Sighting> birds;
  String year;
  time_t asOf = 0;
};

// Upstream's signature: the species set plus a coarse bracket of each count,
// so the panel redraws when the picture would differ, not on every new call.
String signatureOf(const Picture &picture) {
  std::vector<String> parts;
  for (const Sighting &b : picture.birds) {
    int bracket = 0;
    for (uint32_t edge : {1u, 2u, 5u, 15u, 40u, 100u, 300u, 1000u}) bracket += b.count > edge;
    parts.push_back(b.sci + ":" + bracket + (b.isNew ? "*" : ""));
  }
  std::sort(parts.begin(), parts.end());
  uint64_t hash = 0xCBF29CE484222325ULL;  // FNV-1a
  auto mix = [&](const String &text) {
    for (char c : text) hash = (hash ^ uint8_t(c)) * 0x100000001B3ULL;
    hash = (hash ^ 0xFF) * 0x100000001B3ULL;
  };
  mix(String(DRAWING_REVISION) + "," + settings.size + (settings.names ? "n" : "-") + (settings.eyebrow ? "e" : "-") +
      (settings.upsideDown ? "u" : "-") + (settings.mat ? "m" : "-") + (lowBattery() ? "b" : "-") + (watch.charging ? "p" : "-") + (settings.matCheck ? "c" : "-") +
      (settings.aligned() ? String(settings.matLeft) + "," + settings.matRight + "," + settings.matTop + "," + settings.matBottom : String()));
  // The artwork too: a new pack redraws the same birds in it.
  char art[33];
  for (int i = 0; i < 16; i++) snprintf(art + i * 2, 3, "%02x", collage::packId(pack)[i]);
  mix(art);
  if (picture.year.length()) mix(picture.year);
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

// The birds one to a line ("Genus species=count", and a * if it is new), so
// the same picture can be drawn again later with a different footer.
String listOf(const std::vector<Sighting> &birds) {
  String text;
  for (const Sighting &b : birds) text += b.sci + "=" + b.count + (b.isNew ? "*\n" : "\n");
  return text;
}

std::vector<Sighting> birdsFrom(const String &text) {
  std::vector<Sighting> birds;
  for (int at = 0; at < int(text.length());) {
    int end = text.indexOf('\n', at), eq = text.indexOf('=', at);
    if (end < 0) end = text.length();
    if (eq > at && eq < end) {
      birds.push_back({text.substring(at, eq), uint32_t(text.substring(eq + 1, end).toInt()), text[end - 1] == '*'});
    }
    at = end + 1;
  }
  return birds;
}

// The picture last drawn.
Picture lastPicture(Preferences &state) {
  return {birdsFrom(state.getString("birds", "")), state.getString("year", ""), time_t(state.getLong64("looked", 0))};
}

// "3:12 pm", or "15:12" where that is what people write.
String timeOfDay(time_t when) {
  tm at = *localtime(&when);
  char text[16];
  bool amPm = false;
  for (const char *country : {"us", "ca", "au", "nz"}) amPm |= settings.country == country;
  if (amPm) snprintf(text, sizeof text, "%d:%02d %s", at.tm_hour % 12 ? at.tm_hour % 12 : 12, at.tm_min, at.tm_hour < 12 ? "am" : "pm");
  else snprintf(text, sizeof text, "%02d:%02d", at.tm_hour, at.tm_min);
  return text;
}

String dateAndTime(time_t when) {
  tm at = *localtime(&when);
  char month[8];
  strftime(month, sizeof month, "%b ", &at);
  return String(month) + at.tm_mday + ", " + timeOfDay(when);
}

// What to say under the picture: the charge on a charger, that the battery
// wants something, or else when it is from or the year.
String footerNow(const Picture &picture) {
  if (watch.charging) return chargingLine();
  if (timerRanOut) return String("Paused at ") + levelAtWake + "%. Unplug the cable and plug it back in.";
  if (lowBattery()) return "Battery low: plug the cable in underneath.";
  if (picture.year.length()) return picture.year;
  if (picture.asOf < CLOCK_IS_SET) return "";
  return "as of " + dateAndTime(picture.asOf);
}

// Composes and pushes a collage with `footer` under it.
bool draw(const Picture &picture, uint32_t seed, const String &footer, const String &signature) {
  WiFi.disconnect(true);  // the radio is not needed from here, and rendering wants the memory
  WiFi.mode(WIFI_OFF);
  std::vector<collage::Bird> list;
  for (const Sighting &b : picture.birds) list.push_back({b.sci.c_str(), b.count, b.isNew});
  collage::Options options;
  options.year = picture.year.length();
  options.names = settings.names;
  options.eyebrow = settings.eyebrow;
  if (settings.mat && settings.aligned()) {
    options.behindMat(settings.matLeft, settings.matRight, settings.matTop, settings.matBottom);
    options.outline = settings.matCheck;
  } else if (settings.mat) {
    options.behindMat();
  }
  options.size = settings.size / 100.0f;
  options.seed = seed;
  options.footer = footer.c_str();
  options.battery = drawnLevel = levelAtWake;
  options.charging = watch.charging;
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
// its owner would never know to look. Someone who has just pressed the button
// (`asked`) is told at once.
void noteFailure(bool wifi, bool asked) {
  Preferences state;
  state.begin("state");
  time_t now = time(nullptr);
  int64_t since = state.getLong64("failSince", 0);
  int failures = state.getInt("failures", 0) + 1;
  state.putInt("failures", failures);
  if (!since && clockSet()) state.putLong64("failSince", since = now);
  // Without a clock (never online since power-up), count wakes instead.
  int64_t failing = since ? now - since : int64_t(failures) * settings.pollMinutes * 60;
  Picture last = lastPicture(state);
  if (last.birds.empty()) return;
  if (!asked && (failing < SILENT_FAILURE_SECONDS || state.getBool("noted", false) || quietNow())) return;

  String when;
  if (asked && clockSet()) {
    when = " at " + timeOfDay(now);
  } else if (since) {
    char day[16];
    time_t start = since;
    strftime(day, sizeof day, " since %A", localtime(&start));
    when = day;
  }
  String footer = wifi ? (asked ? "No Wi-Fi" : "Offline") + when + ". Hold the back button to reconnect."
                       : "No word from BirdWeather" + when + ".";
  String signature = state.getString("sig", "");
  uint32_t seed = state.getUInt("seed", 1);
  int64_t refreshed = state.getLong64("refreshed", 0);
  state.end();
  Serial.println(footer);
  if (draw(last, seed, footer, signature)) {
    state.begin("state");
    state.putBool("noted", true);
    state.putLong64("refreshed", refreshed);  // the next picture need not wait for this one
  }
}

// The same birds again with the battery as it is now, for when a cable goes in
// or comes out and the network cannot be reached.
void redrawBattery() {
  Preferences state;
  state.begin("state", true);
  Picture last = lastPicture(state);
  String signature = state.getString("sig", "");
  uint32_t seed = state.getUInt("seed", 1);
  state.end();
  if (!last.birds.empty()) draw(last, seed, footerNow(last), signature);
}

// Joins the saved network and asks the network for the time.
bool connect(bool &networkTime) {
  WiFi.setHostname(HOME_NAME);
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

// For this long after a cable goes in the frame stays up, web page and all:
// time to set it up, without wearing the battery or keeping the board warm for
// as long as it hangs there plugged in.
constexpr int PLUGGED_SECONDS = 30 * 60;
int64_t plugStayLeft() {
  Preferences state;
  state.begin("state", true);
  int64_t left = state.getLong64("stayUntil", 0) - time(nullptr);
  return watch.charging && left <= PLUGGED_SECONDS ? std::max<int64_t>(left, 0) : 0;
}

// An update takes a few minutes in which nothing else would show, so someone
// waiting at the frame is told: the picture they have, with a line saying so.
void sayInstalling(const String &what) {
  Preferences state;
  state.begin("state", true);
  Picture last = lastPicture(state);
  uint32_t seed = state.getUInt("seed", 1);
  state.end();
  if (last.birds.empty()) return;
  // Under a signature no picture has, so the next one is drawn whatever comes of this.
  draw(last, seed, what + ". This takes a few minutes.", "installing");
  bool networkTime;
  connect(networkTime);  // drawing turned the radio off
}

// How this wake's look for an update went, for the web page.
String updateNote;

void lookForUpdate(bool someoneWaits, const Installing &installing) {
  if (trial) {
    updateNote = "just installed and still settling in";
    return;
  }
  switch (checkForUpdate(pack, artNow(), someoneWaits, installing)) {  // restarts if it installs anything
    case Looked::NOT_YET: break;
    case Looked::NOTHING_NEW: updateNote = "up to date"; break;
    case Looked::NO_ANSWER: updateNote = "could not check for updates"; break;
    case Looked::FAILED: updateNote = "could not install an update"; break;
  }
}

// `redraw` draws the picture even if the birds have not changed, so a press
// of the button always shows that something happened. `cable` says a charger
// was just connected, disconnected or finished, which the picture has to show
// even if the network is down. False if it was.
bool run(bool redraw, charge::Event cable = charge::NOTHING) {
  lowDecided = -1;
  levelAtWake = batteryLevel();
  bool asked = redraw || cable;  // someone is at the frame
  redraw |= cable || (watch.charging && (levelAtWake >= drawnLevel + LEVEL_STEP ||
                                         (levelAtWake >= charge::ENOUGH_PERCENT && drawnLevel < charge::ENOUGH_PERCENT)));
  if (timerRanOut && time(nullptr) - watch.since > PAUSED_NOTE_SECONDS) {
    timerRanOut = false;  // the cable is long out, or nobody is going to move it
    redraw = true;
  }
  bool newArt = false;
  {
    // The battery note appearing or going is worth a redraw whatever the schedule says.
    Preferences state;
    state.begin("state", true);
    if (lowBattery() != state.getBool("lowShown", false)) redraw = true;
    newArt = state.getBool("newArt", false);
    asked |= state.getBool("drawNow", false);
  }
  redraw |= asked;
  // Other artwork does not wait for the gap between redraws, only for the
  // hours an owner has set. It is a long download: not on a low battery, and
  // not by a version that may yet be sent back.
  bool mayUpdate = !trial && !lowBattery();
  bool art = settings.redrawMode == Settings::WITH_A_GAP && (newArt || (mayUpdate && artworkDue(artNow())));
  // A version on trial does not wait either: the sooner it is proven the better.
  bool unproven = trial && !trialOnline;
  bool networkTime = false;
  if (!redraw && !art && !unproven && !redrawAllowed()) {
    // Goes online all the same, for an update and for what the report brings.
    bool online = mayUpdate && !quietNow() && connect(networkTime);
    if (online) lookForUpdate(false, Installing());
    finish(online ? "not time to redraw yet; checked in" : "not time to redraw yet; skip");
    return true;
  }
  if (!connect(networkTime)) {
    finish("wifi: could not connect");
    // Details that have never worked are most likely a mistyped password.
    if (!settings.verified && !BENCH_BUILD) setupMode();
    else if (cable) redrawBattery();
    else noteFailure(true, asked);
    return false;
  }
  if (!settings.verified) {
    settings.verified = true;
    settings.save();
  }
  if (cable == charge::STARTED) {
    Preferences state;
    state.begin("state");
    state.putLong64("stayUntil", time(nullptr) + PLUGGED_SECONDS);
  }
  // Plugging it in or pressing the button also gets the latest version, at
  // once. Not a cable coming out: what they want to see then is the picture.
  bool waiting = asked && cable != charge::STOPPED && cable != charge::FILLED;
  if (clockSet() && mayUpdate && !(waiting && updateNote.length())) {
    lookForUpdate(waiting, waiting ? sayInstalling : Installing());
  }
  if (unproven) trialOnline = updatesReachable();

  Picture picture;
  int year = yearToLookBackOn();
  if (!(year && fetchYear(settings, pack, year, picture.birds, picture.year)) && !fetchBirds(settings, pack, picture.birds)) {
    finish("bird lookup failed");
    if (cable) redrawBattery();
    else noteFailure(false, asked);
    return true;
  }
  picture.asOf = time(nullptr);
  resolveTimezone(settings, postalState());
  String signature = signatureOf(picture);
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
    return true;
  }
  if (!changed && !healDue) {
    finish("no change; skip");
    return true;
  }
  Serial.printf("refresh: %s, %u birds\n", changed ? "changed" : "heal", unsigned(picture.birds.size()));
  uint32_t seed = esp_random();
  bool low = lowBattery();
  state.putString("birds", listOf(picture.birds));
  state.putString("year", picture.year);
  state.putUInt("seed", seed);
  state.putBool("noted", false);
  state.end();
  if (draw(picture, seed, footerNow(picture), signature)) {
    finish("panel updated");
    state.begin("state");
    if (newArt) state.remove("newArt");
    state.remove("drawNow");
    state.putBool("lowShown", low);
  } else {
    finish(String("drawing failed; panel: ") + el133uf1::lastReport());
  }
  return true;
}

// Watches for the cable coming out while the frame is up. The radio makes the
// voltage jumpy, so it takes two low readings in a row, and then this only ends
// the wait: asleep, the usual readings decide.
class CableWatch {
 public:
  CableWatch() : until(time(nullptr) + plugStayLeft()) {
    here.charging = true;
    here.since = time(nullptr);
    here.first = int16_t(battery::millivolts(64));
  }
  bool in() {
    if (time(nullptr) >= until) return false;
    if (millis() - last < 60000) return true;
    last = millis();
    int mv = battery::millivolts(64);
    if (!here.suspicious(mv, time(nullptr))) here.remember(mv), low = 0;
    else if (++low == 2) until = 0;
    return until;
  }

 private:
  charge::Watch here{};
  int64_t until;
  int low = 0;
  uint32_t last = millis();
};

// Someone has pressed the button or plugged a cable in, and now has their
// picture. While they are at it, keeps the web page up on the home network for
// a few minutes. True if the picture should be drawn again: they pressed the
// button, changed something, or left the alignment rulers on the panel.
bool attend() {
  bool networkTime;
  if (lowBattery() || !settings.verified || (WiFi.status() != WL_CONNECTED && !connect(networkTime))) return false;
  restartIfHung(false);
  bool rulers = false;
  CableWatch cable;
  PageHooks page = {batteryLine(), report::pushProblem(), [&] { rulers = showRulers(); }, startAgain};
  if (!updateNote.length()) lookForUpdate(true, sayInstalling);
  page.updates = updateNote;
  page.update = [](const std::function<void()> &installing) {
    tryAgain();
    lookForUpdate(true, [&](const String &what) {
      installing();
      sayInstalling(what);
    });
    return updateNote;
  };
  page.pressed = [] { return digitalRead(BUTTON) == LOW; };
  page.stay = [&] { return cable.in(); };
  bool again = runAtHome(settings, page);
  if (again) updateNote = "";  // look again when it is pressed again
  restartIfHung(true);
  return again || rulers;
}

// Tell the owner's servers, if they have any, how the wake went. A wake
// that stayed offline goes online for it only on the bench or after an update.
// The server may answer with a change someone has left there for this frame
// (adjust.h). True if it did, and the picture should be drawn again.
bool sendReport(const char *event, bool goOnline) {
  if (!report::enabled() || !settings.complete()) return false;
  if (WiFi.status() != WL_CONNECTED) {
    bool networkTime;
    if (!goOnline || !connect(networkTime)) return false;
  }
  report::push();
  String answer;
  JsonDocument wish;
  if (!report::send(event, settings.size, &answer) || deserializeJson(wish, answer) || !wish["settings"].is<JsonObject>()) return false;
  String error;
  if (adjust(settings, wish["settings"], false, error)) settings.save();
  report::granted(wish["wish"] | 0, error);
  Serial.printf("report: asked to change %s: %s\n", wish["settings"].as<String>().c_str(), error.length() ? error.c_str() : "done");
  return !error.length();
}

#ifdef BENCH
#include "bench.inc"
#endif

}  // namespace

void setup() {
  if (esp_reset_reason() == ESP_RST_DEEPSLEEP) el133uf1::noteSleep();
  if (kept != KEPT || esp_reset_reason() == ESP_RST_POWERON) {
    watch = charge::Watch{};
    dueAt = drawnLevel = 0;
    timerRanOut = false;
    kept = KEPT;
  }
  if (esp_reset_reason() != ESP_RST_DEEPSLEEP) beginTrial();
  restartIfHung(true);
  // Most wakes are only to read the battery, then go straight back to sleep.
  bool timer = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER, justUpdated = false;
  charge::Event cable = readBattery();
  if (timer && cable == charge::NOTHING && time(nullptr) < dueAt) {
    if (!trial || !trialOnline || ++trialNaps < TRIAL_NAPS) nap();
    // The trial is passed. Look at once for the artwork that goes with it.
    esp_ota_mark_app_valid_cancel_rollback();
    trial = false;
    justUpdated = true;
    checkSoon();
  }
  Serial.begin(115200);
  settings.load();
  report::sendTo(settings.reportUrl, settings.prometheus);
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
    if (settings.complete() && connect(networkTime)) checkForUpdate(nullptr, artNow());
    deepSleep();
  }
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  bool pressed = cause == ESP_SLEEP_WAKEUP_EXT0;
  // Holding the button is the one way to the setup page, at power-up too: the
  // reset button is next to it and easily pressed by accident.
  bool setUp = buttonHeld() || !settings.complete();
  if (setUp) setupMode();
  // Nobody used the setup page, or they left it: the birds come back at once.
  bool online = settings.complete() && run(pressed || setUp, cable);
  if (pressed || setUp || cable != charge::NOTHING) report::tryAgain();
  const char *events[] = {"wake", "charging started", "charging stopped", "battery full"};
  if (sendReport(newFirmware ? "new firmware" : events[cable], BENCH_BUILD || newFirmware || cable != charge::NOTHING) && !quietNow()) {
    online = run(true);
    sendReport("changed", true);
  }
  // After an update too, for whoever sent it: nobody has to go to the frame.
  if (online && (pressed || justUpdated || (!trial && plugStayLeft()))) {
    String reports = settings.reportUrl, prometheus = settings.prometheus;
    while (attend()) {
      if (buttonHeld()) setupMode();
      run(true);
    }
    // A program gave the frame somewhere to report to: do that now, not at the next wake.
    if (reports != settings.reportUrl || prometheus != settings.prometheus) {
      report::sendTo(settings.reportUrl, settings.prometheus);
      sendReport("changed", true);
    }
  }
  deepSleep();
}

void loop() {}
