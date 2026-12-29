// Runs the charge detector against made-up cells, on a PC.
//   g++ -O2 -std=c++17 -Wall -Ifirmware/lib/charge tools/charge_test.cpp -o charge_test && ./charge_test
//
// The cell: a resting voltage, a series resistance, and a slow part that takes
// minutes to build up and to fade. The reading: noise on top. These numbers
// are typical ones, not measurements of the frame's own battery.
#include <cmath>
#include <cstdio>
#include <random>

#include "charge.h"

namespace {

struct Cell {
  float rest, ohms, slowOhms, noise;
  float slow = 0;
  std::mt19937 random;
  // Some minutes at `amps` into the cell (negative: out of it).
  int minute(float amps, float mAh, int minutes = 1) {
    for (int i = 0; i < minutes; i++) {
      rest += amps * 1000 / 60 / mAh * 900;  // roughly 0.9 V from empty to full
      slow += (amps * slowOhms * 1000 - slow) * 0.1f;
    }
    return read(amps);
  }
  int read(float amps) {
    return lroundf(rest + amps * ohms * 1000 + slow + std::normal_distribution<float>(0, noise)(random));
  }
};

int failures = 0;
void expect(bool ok, const char *what, float a, float b) {
  if (ok) return;
  failures++;
  printf("FAILED %s (%.3f, %.1f)\n", what, a, b);
}

// As the firmware does it: a suspicious reading is taken again.
charge::Event feed(charge::Watch &watch, Cell &cell, float amps, int64_t now, float mAh, int minutes = 1) {
  int mv = cell.minute(amps, mAh, minutes);
  if (watch.suspicious(mv, now)) {
    int sum = 0;
    for (int i = 0; i < 8; i++) sum += cell.read(amps);
    mv = sum / 8;
  }
  return watch.take(mv, now);
}

}  // namespace

int main() {
  constexpr float IDLE = -0.0005f, CHARGING = 0.297f;
  int plugged = 0, worst = 0, runs = 0;
  for (float ohms : {0.05f, 0.08f, 0.12f}) {
    for (float level : {3550.0f, 3750.0f, 3950.0f}) {
      for (unsigned seed = 0; seed < 40; seed++) {
        runs++;
        Cell cell{level, ohms, 0.04f, 2.0f, 0, std::mt19937(seed)};
        charge::Watch watch{};
        int64_t now = 0;
        // Three days at rest, with a wake every half hour that loads the cell for a while.
        for (int m = 0; m < 3 * 24 * 60; m++, now += 60) {
          if (m % 30 == 29) cell.slow -= 4;
          expect(feed(watch, cell, IDLE, now, 8000) == charge::NOTHING, "quiet at rest", ohms, level);
        }
        // The cable goes in.
        int waited = 0;
        while (waited < 60 && feed(watch, cell, CHARGING, now += 60, 8000) != charge::STARTED) waited++;
        expect(waited < 15, "notices the cable going in", ohms, level);
        plugged += waited <= 1;
        worst = std::max(worst, waited + 1);
        // Seven hours on the charger, then the cable comes out.
        for (int m = 0; m < 7 * 60; m++) {
          expect(feed(watch, cell, CHARGING, now += 60, 8000) != charge::STOPPED, "steady while charging", ohms, level);
        }
        waited = 0;
        while (waited < 60 && feed(watch, cell, IDLE, now += 60, 8000) != charge::STOPPED) waited++;
        expect(waited < 15, "notices the cable coming out", ohms, level);
        for (int m = 0; m < 6 * 60; m++) {
          expect(feed(watch, cell, IDLE, now += 60, 8000) == charge::NOTHING, "quiet after charging", ohms, level);
        }
      }
    }
  }
  // Nearly empty, the real frame's readings scatter by 5 mV: hardly ever a cable
  // that is not there, and still a real one soon enough.
  int imagined = 0, missed = 0;
  for (unsigned seed = 0; seed < 100; seed++) {
    Cell cell{3580, 0.1f, 0.04f, 5.0f, 0, std::mt19937(seed)};
    charge::Watch watch{};
    int64_t now = 0;
    for (int m = 0; m < 24 * 60; m++, now += 60) imagined += feed(watch, cell, IDLE, now, 8000) == charge::STARTED;
    watch.charging = false;
    int waited = 0;
    while (waited < 60 && feed(watch, cell, CHARGING, now += 60, 8000) != charge::STARTED) waited++;
    missed += waited >= 15;
  }
  expect(imagined <= 25, "imagines few cables on a jumpy cell, in 100 days", imagined, 0);
  expect(!missed, "notices a cable on a jumpy cell", missed, 0);
  printf("on a jumpy cell: %d cables imagined in 100 days, %d real ones missed\n", imagined, missed);
  // As the frame really reads it: every half hour once the cell has settled.
  // Falling fast, nearly empty, is the hard case.
  int quiet = 0, late = 0, atOnce = 0, trips = 0;
  for (float amps : {-0.0005f, -0.03f, -0.12f}) {
    for (float noise : {2.0f, 5.0f}) {
      for (unsigned seed = 0; seed < 100; seed++) {
        trips++;
        Cell cell{3750, 0.1f, 0.04f, noise, 0, std::mt19937(seed)};
        charge::Watch watch{};
        int64_t now = 0;
        auto next = [&](float current) {
          int minutes = watch.settled() ? charge::AT_REST_SECONDS / 60 : 1;
          return feed(watch, cell, current, now += minutes * 60, 8000, minutes);
        };
        while (now < 24 * 3600) quiet += next(amps) == charge::STARTED;
        // The cable goes in, and the owner presses REFRESH.
        watch.charging = false;
        while (!watch.settled()) next(amps);
        bool seen = feed(watch, cell, 0.297f, now += 5, 8000, 0) == charge::STARTED;
        atOnce += seen;
        // If not then, by the second look.
        for (int i = 0; i < 2 && !seen; i++) seen = next(0.297f) == charge::STARTED;
        late += !seen;
        // Out again, and soon back in to restart the charger's timer.
        for (int i = 0; i < 60; i++) next(0.297f);
        watch.charging = true;
        int waited = 0;
        while (waited < 60 && next(amps) != charge::STOPPED) waited++;
        for (int i = 0; i < 4; i++) next(amps);
        for (waited = 0; waited < 60 && !watch.charging; waited++) next(0.297f);
        expect(waited < 15, "notices the cable going back in", amps, noise);
      }
    }
  }
  expect(quiet <= trips / 20, "imagines few cables, reading every half hour", quiet, trips);
  expect(atOnce >= trips * 9 / 10, "notices a cable at once when asked", atOnce, trips);
  expect(late <= trips / 100, "notices a cable by the second half hour", late, trips);
  printf("every half hour: %d cables imagined in %d days; of as many real ones, %d noticed at once, %d late\n", quiet, trips, atOnce, late);
  // Nearly full: says so once, and not that it stopped.
  Cell cell{4120, 0.08f, 0.04f, 2.0f, 0, std::mt19937(7)};
  charge::Watch watch{};
  int64_t now = 0;
  for (int m = 0; m < 30; m++) feed(watch, cell, IDLE, now += 60, 8000);
  int filled = 0, stopped = 0;
  for (int m = 0; m < 8 * 60; m++) {
    charge::Event e = feed(watch, cell, cell.rest < 4165 ? CHARGING : 0.03f, now += 60, 8000);
    filled += e == charge::FILLED;
    stopped += e == charge::STOPPED;
  }
  expect(filled == 1, "says it is full once", filled, stopped);
  // Its timer runs out short of full: that looks like the cable coming out, after about eight hours.
  cell = Cell{3700, 0.08f, 0.04f, 2.0f, 0, std::mt19937(8)};
  watch = {};
  for (int m = 0; m < 30; m++) feed(watch, cell, IDLE, now += 60, 8000);
  int64_t started = 0;
  bool ranOut = false;
  for (int m = 0; m < 12 * 60; m++) {
    charge::Event e = feed(watch, cell, m < 8 * 60 ? CHARGING : 0.001f, now += 60, 8000);
    if (e == charge::STARTED) started = now;
    if (e == charge::STOPPED) ranOut = charge::timedOut(now - started);
  }
  expect(ranOut, "tells that the charger's timer may have run out", 0, 0);
  // Full, and left plugged in or not: it does not say "charging" for ever.
  expect(!charge::timedOut(3 * 3600), "three hours is not the timer", 0, 0);
  // No battery at all.
  watch = {};
  for (int m = 0; m < 20; m++) expect(watch.take(0, m) == charge::NOTHING, "no battery", 0, 0);
  printf("%d of %d cables noticed within two minutes, the slowest after %d; %d failure(s)\n", plugged, runs, worst, failures);
  return failures != 0;
}
