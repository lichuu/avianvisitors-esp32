#include "el133uf1.h"

#include <SPI.h>
#include <driver/gpio.h>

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
  if (!init()) return false;

  command(BOTH, CCSET, {0x01});
  if (!waitReady(5000)) return false;
  delay(10);
  sendHalf(LEFT, pixels);
  sendHalf(RIGHT, pixels);

  command(BOTH, PON);
  if (!waitReady(5000)) return false;
  delay(30);

  // The refresh takes around half a minute. Powering off before it finishes
  // can latch the panel into a fault, so wait for busy to assert, then clear.
  command(BOTH, DRF, {0x00});
  bool started = !waitWhile(HIGH, 5000);
  bool finished = started && waitReady(90000);
  delay(30);
  if (started && !finished) return false;

  command(BOTH, POF, {0x00});
  waitReady(5000);
  command(LEFT, DSLP, {0xA5});
  return finished;
}

void powerDown() {
  pinMode(PIN_ENABLE, OUTPUT);
  digitalWrite(PIN_ENABLE, LOW);
  gpio_hold_en(gpio_num_t(PIN_ENABLE));
  gpio_deep_sleep_hold_en();
}

}  // namespace el133uf1
