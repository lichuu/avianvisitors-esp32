// The battery's level, from its voltage.
#pragma once

#include <Arduino.h>

namespace battery {

// Below LOW_PERCENT the frame says so on the picture; the note stays until the cell is
// back above RECOVERED_PERCENT, so a level hovering at the line does not flicker the panel.
constexpr int LOW_PERCENT = 15, RECOVERED_PERCENT = 30;

// For the bench: a pretend reading in millivolts, or -1 to measure.
inline int &pretend() {
  static int mv = -1;
  return mv;
}

// The EE02 board halves the battery voltage onto GPIO 1; GPIO 6 is its
// measuring switch. Returns millivolts, or 0 with no battery connected. More
// `samples` make a steadier reading, at 2 ms each.
inline int millivolts(int samples = 16) {
  if (pretend() >= 0) return pretend();
  const int ADC = 1, ENABLE = 6;
  pinMode(ENABLE, OUTPUT);
  digitalWrite(ENABLE, HIGH);
  analogSetPinAttenuation(ADC, ADC_11db);
  delay(20);
  uint32_t sum = 0;
  for (int i = 0; i < samples; i++) {
    sum += analogReadMilliVolts(ADC);
    delay(2);
  }
  digitalWrite(ENABLE, LOW);
  int mv = int(sum * 2 / samples);  // the average, doubled
  return mv < 2000 ? 0 : mv;
}

// A lithium cell's voltage falls unevenly as it empties, so this follows the
// usual resting curve. It is an estimate: a cell reads high while it charges
// and low while the radio is on, by five or ten points either way.
inline int percent(int mv) {
  static const int CURVE[][2] = {{4200, 100}, {4100, 90}, {4000, 80}, {3920, 70}, {3850, 60}, {3800, 50},
                                 {3760, 40},  {3720, 30}, {3680, 20}, {3600, 10}, {3300, 0}};
  if (mv >= CURVE[0][0]) return 100;
  for (size_t i = 1; i < sizeof CURVE / sizeof CURVE[0]; i++) {
    if (mv >= CURVE[i][0]) {
      return CURVE[i][1] + (mv - CURVE[i][0]) * (CURVE[i - 1][1] - CURVE[i][1]) / (CURVE[i - 1][0] - CURVE[i][0]);
    }
  }
  return 0;
}

}  // namespace battery
