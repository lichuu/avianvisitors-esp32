#include "el133uf1.h"

#include <SPI.h>
#include <driver/gpio.h>
#include <soc/rtc_cntl_reg.h>

namespace el133uf1 {
namespace {

// EE02 wiring, from Seeed_GFX's USE_XIAO_EPAPER_DISPLAY_BOARD_EE02 setup.
constexpr int PIN_SCLK = 7;  // D8
constexpr int PIN_MOSI = 9;  // D10
constexpr int PIN_CS_LEFT = 44;
constexpr int PIN_CS_RIGHT = 41;
constexpr int PIN_DC = 10;
constexpr int PIN_BUSY = 4;  // low while the panel is busy
constexpr int PIN_RESET = 38;
constexpr int PIN_ENABLE = 43;  // PWR_EN: high switches the 3.3 V rail on
// The rail has a 10K resistor to this pin, which nothing here uses. (It goes to
// a memory chip that is on the same rail.)
constexpr int PIN_RAIL = 40;

// The glass is two 600x1600 halves, each with its own controller. Setup
// commands go to both or to the left one, which also runs the power supply.
constexpr uint8_t LEFT = 1, RIGHT = 2, BOTH = LEFT | RIGHT;
constexpr int HALF_ROW_BYTES = WIDTH / 4;

constexpr uint8_t PSR = 0x00, PWR = 0x01, POF = 0x02, PON = 0x04, BTST_N = 0x05, BTST_P = 0x06,
                  DSLP = 0x07, DTM = 0x10, DRF = 0x12, PLL = 0x30, CDI = 0x50, TCON = 0x60,
                  TRES = 0x61, ANTM = 0x74, AGID = 0x86, DCDC = 0xA5, BUCK_BOOST_VDDN = 0xB0,
                  TFT_VCOM_POWER = 0xB1, EN_BUF = 0xB6, BOOST_VDDP_EN = 0xB7, CCSET = 0xE0,
                  PWS = 0xE3, CMD66 = 0xF0;

const SPISettings SPI_SETTINGS(10000000, MSBFIRST, SPI_MODE0);

void select(uint8_t chips) {
  digitalWrite(PIN_CS_LEFT, chips & LEFT ? LOW : HIGH);
  digitalWrite(PIN_CS_RIGHT, chips & RIGHT ? LOW : HIGH);
}

void command(uint8_t chips, uint8_t cmd, std::initializer_list<uint8_t> data = {}) {
  SPI.beginTransaction(SPI_SETTINGS);
  select(chips);
  digitalWrite(PIN_DC, LOW);
  SPI.transfer(cmd);
  digitalWrite(PIN_DC, HIGH);
  for (uint8_t b : data) SPI.transfer(b);
  select(0);
  SPI.endTransaction();
}

bool waitWhile(int level, uint32_t timeoutMs) {
  uint32_t start = millis();
  while (digitalRead(PIN_BUSY) == level) {
    if (millis() - start > timeoutMs) return false;
    delay(2);
  }
  return true;
}

bool waitReady(uint32_t timeoutMs) { return waitWhile(LOW, timeoutMs); }

// Whether the panel really has power. Pulled each way, the pin follows a rail
// that is on (11) or off (00); 01 would mean that the resistor is not there.
void readRail(char (&said)[32], const char *after = "") {
  pinMode(PIN_RAIL, INPUT_PULLDOWN);
  delay(2);
  int low = digitalRead(PIN_RAIL);
  pinMode(PIN_RAIL, INPUT_PULLUP);
  delay(2);
  int high = digitalRead(PIN_RAIL);
  pinMode(PIN_RAIL, INPUT);
  snprintf(said, sizeof said, "%s (%d%d%s)", low ? "on" : high ? "unknown" : "off", low, high, after);
}
char railAsleep[32] = "", railDrawing[32] = "";

// Where the last show() stopped, for whoever is watching the serial port.
char report[96] = "not run";
bool stopped(const char *step, uint32_t began) {
  snprintf(report, sizeof report, "stopped at: %s (%lu ms in)", step, millis() - began);
  return false;
}

// Seeed's T133A01 init sequence.
bool init() {
  gpio_hold_dis(gpio_num_t(PIN_ENABLE));  // powerDown() pins it low through sleep
  pinMode(PIN_BUSY, INPUT);
  for (int pin : {PIN_ENABLE, PIN_CS_LEFT, PIN_CS_RIGHT, PIN_DC, PIN_RESET}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
  }
  SPI.begin(PIN_SCLK, -1, PIN_MOSI, -1);

  digitalWrite(PIN_RESET, LOW);
  delay(30);
  digitalWrite(PIN_RESET, HIGH);
  delay(300);
  readRail(railDrawing);
  if (!waitReady(5000)) return false;

  command(LEFT, ANTM, {0x00, 0x0C, 0x0C, 0xD9, 0xDD, 0xDD, 0x15, 0x15, 0x55});
  command(BOTH, CMD66, {0x49, 0x55, 0x13, 0x5D, 0x05, 0x10});
  command(BOTH, PSR, {0xDF, 0x69});
  command(BOTH, PLL, {0x08});
  command(LEFT, DCDC, {0x44, 0x54, 0x00});
  command(BOTH, CDI, {0x37});
  command(BOTH, TCON, {0x03, 0x03});
  command(BOTH, AGID, {0x10});
  command(BOTH, PWS, {0x22});
  command(BOTH, TRES, {0x04, 0xB0, 0x03, 0x20});
  command(LEFT, PWR, {0x0F, 0x00, 0x28, 0x2C, 0x28, 0x38});
  command(LEFT, EN_BUF, {0x07});
  command(LEFT, BTST_P, {0xE0, 0x20});
  command(LEFT, BOOST_VDDP_EN, {0x01});
  command(LEFT, BTST_N, {0xE0, 0x20});
  command(LEFT, BUCK_BOOST_VDDN, {0x01});
  command(LEFT, TFT_VCOM_POWER, {0x02});
  return true;
}

void sendHalf(uint8_t chip, const uint8_t *pixels) {
  SPI.beginTransaction(SPI_SETTINGS);
  select(chip);
  digitalWrite(PIN_DC, LOW);
  SPI.transfer(DTM);
  digitalWrite(PIN_DC, HIGH);
  const uint8_t *row = pixels + (chip == RIGHT ? HALF_ROW_BYTES : 0);
  for (int y = 0; y < HEIGHT; y++, row += 2 * HALF_ROW_BYTES) SPI.writeBytes(row, HALF_ROW_BYTES);
  select(0);
  SPI.endTransaction();
}

}  // namespace

bool show(const uint8_t *pixels) {
  uint32_t began = millis();
  if (!init()) return stopped("reset: the panel never signalled ready", began);

  command(BOTH, CCSET, {0x01});
  if (!waitReady(5000)) return stopped("after the colour setting command", began);
  delay(10);
  sendHalf(LEFT, pixels);
  sendHalf(RIGHT, pixels);
  uint32_t sent = millis() - began;

  command(BOTH, PON);
  if (!waitReady(5000)) return stopped("power on: its supply never came up", began);
  delay(30);

  // The refresh takes around half a minute. Powering off before it finishes
  // can latch the panel into a fault, so wait for busy to assert, then clear.
  command(BOTH, DRF, {0x00});
  uint32_t asked = millis();
  bool started = waitWhile(HIGH, 5000);    // true once BUSY goes low
  if (!started) {
    // Never went busy: either it ignored the command or it finished faster
    // than we could look. Give it the time a refresh takes before powering off.
    delay(30000);
  } else if (!waitReady(90000)) {
    return stopped("refresh: still busy after 90 s", began);
  }
  uint32_t refresh = millis() - asked;
  delay(30);

  command(BOTH, POF, {0x00});
  waitReady(5000);
  command(BOTH, DSLP, {0xA5});  // each half would otherwise stay awake for as long as it has power
  snprintf(report, sizeof report, "%s: data sent by %lu ms, refresh took %lu ms, %lu ms in all",
           started ? "drawn" : "refresh never signalled busy", sent, refresh, millis() - began);
  return started;
}

const char *lastReport() { return report; }

void noteSleep() {
  // The pin is still held as it was while asleep, so this is what it was then.
  char pin[16];
  bool held = READ_PERI_REG(RTC_CNTL_DIG_PAD_HOLD_REG) & BIT(PIN_ENABLE - 21);
  snprintf(pin, sizeof pin, ", switch %d%s", digitalRead(PIN_ENABLE), held ? " held" : "");
  readRail(railAsleep, pin);
}

String powerReport() {
  String said;
  if (*railAsleep) said = String("asleep: ") + railAsleep + "; ";
  if (*railDrawing) said += String("drawing: ") + railDrawing + "; ";
  return said;
}

void probe(Print &out) {
  // BUSY read three ways tells a line nobody is driving from one held low.
  auto busy = [&](const char *when) {
    int levels[3];
    const uint8_t modes[3] = {INPUT, INPUT_PULLUP, INPUT_PULLDOWN};
    for (int i = 0; i < 3; i++) {
      pinMode(PIN_BUSY, modes[i]);
      delay(5);
      levels[i] = digitalRead(PIN_BUSY);
    }
    pinMode(PIN_BUSY, INPUT);
    const char *meaning = levels[1] != levels[2] ? "not driven (floating)" : levels[1] ? "driven high (ready)" : "driven low (busy)";
    out.printf("  BUSY %s: plain %d, pulled up %d, pulled down %d -> %s\n", when, levels[0], levels[1], levels[2], meaning);
  };
  gpio_hold_dis(gpio_num_t(PIN_ENABLE));
  for (int pin : {PIN_ENABLE, PIN_CS_LEFT, PIN_CS_RIGHT, PIN_DC, PIN_RESET}) pinMode(pin, OUTPUT);
  digitalWrite(PIN_CS_LEFT, HIGH);
  digitalWrite(PIN_CS_RIGHT, HIGH);
  digitalWrite(PIN_RESET, HIGH);
  digitalWrite(PIN_ENABLE, LOW);
  delay(300);
  busy("with the panel's power rail off");
  digitalWrite(PIN_ENABLE, HIGH);
  delay(300);
  busy("300 ms after power on");
  digitalWrite(PIN_RESET, LOW);
  delay(30);
  busy("while held in reset");
  digitalWrite(PIN_RESET, HIGH);
  uint32_t start = millis();
  int last = -1;
  while (millis() - start < 3000) {
    int now = digitalRead(PIN_BUSY);
    if (now != last) out.printf("  BUSY went %d at %lu ms after reset\n", now, millis() - start);
    last = now;
    delay(1);
  }
  busy("3 s after reset");
}

void powerDown() {
  pinMode(PIN_ENABLE, OUTPUT);
  digitalWrite(PIN_ENABLE, LOW);
  // A pin held through sleep wakes up held at its default level, and this one's
  // is high: the serial port's output. Let go of it, or it stays there.
  gpio_hold_dis(gpio_num_t(PIN_ENABLE));
  gpio_hold_en(gpio_num_t(PIN_ENABLE));
  gpio_deep_sleep_hold_en();
}

}  // namespace el133uf1
