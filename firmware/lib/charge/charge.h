// Tells from the battery's voltage alone when a charger is connected.
//
// The EE02 board wires neither USB power nor the charger's status pins to the
// ESP32, so nothing can wake the frame when a cable goes in. But a cell's
// voltage steps up when current starts flowing into it and down when it stops,
// while a cell at rest only ever drifts down. The frame reads the voltage with
// the radio off, and this looks for the step: every half hour at rest, and once
// a minute on the charger and for a while after it.
//
// Portable C++ with no Arduino dependencies: tools/charge_test.cpp runs it on
// a PC against made-up cells. It lives in the clock's memory through deep
// sleep, so it is plain data with no constructor.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace charge {

constexpr int EVERY_SECONDS = 60, AT_REST_SECONDS = 30 * 60;
// How far the voltage must move, in millivolts, within the last HISTORY
// readings. 300 mA into a big cell lifts it by about 20 at once.
constexpr int STEP_MV = 12, HISTORY = 10;
// And how many times the usual scatter of the readings. A nearly empty cell is
// twice as jumpy as a half full one, enough to look like a cable now and then.
constexpr float SPREADS = 3;
// At this voltage, with current still flowing in, the cell is as good as full.
constexpr int FULL_MV = 4170;
// The charger's own numbers, from its resistors on the board: BQ24070, 3.57K
// on ISET1 and 80.6K on TMR. It gives up when its safety timer runs out, full
// or not, and starts again only once the cable has been out.
constexpr int CHARGE_MA = 297;
constexpr float TIMER_HOURS = 8.06f;
// Where the owner is told to unplug. A pouch cell lasts longest if it does not
// sit full, and the frame has no way to stop the charger itself.
constexpr int ENOUGH_PERCENT = 80;
// Past the longest that timer can run, nothing is charging, whatever was seen.
constexpr float GIVE_UP_HOURS = 9.6f;

enum Event { NOTHING, STARTED, STOPPED, FILLED };

struct Watch {
  int16_t recent[HISTORY];
  uint8_t count;
  bool charging, full;
  int16_t lift;     // how far charging holds the voltage above the cell's own, mV
  int16_t first;    // the first reading on the charger
  int64_t since;    // when charging started, or when it last stopped

  void remember(int mv) {
    if (count == HISTORY) std::copy(recent + 1, recent + HISTORY, recent), count--;
    recent[count++] = int16_t(mv);
  }

  // What to compare with: the middle one of the few lowest readings at rest,
  // of the few highest on the charger, so one stray reading does not set it.
  int level() const {
    int16_t sorted[HISTORY] = {};
    for (int i = 0; i < count; i++) {
      int at = i;
      for (; at > 0 && sorted[at - 1] > recent[i]; at--) sorted[at] = sorted[at - 1];
      sorted[at] = recent[i];
    }
    int in = std::min<int>(count - 1, 2);
    return charging ? sorted[count - 1 - in] : sorted[in];
  }

  // How big a step has to be to stand out from these readings, in millivolts.
  // Their scatter is taken from one reading to the next: over the hours these
  // may span, a nearly empty cell falls a long way, and that is not scatter.
  int step() const {
    int squares = 0;
    for (int i = 1; i < count; i++) squares += (recent[i] - recent[i - 1]) * (recent[i] - recent[i - 1]);
    return std::max(STEP_MV, int(lroundf(SPREADS * std::sqrt(squares / 2.0f / std::max(count - 1, 1)))));
  }

  // Whether nothing has happened for long enough to read the battery less often.
  bool settled() const { return !charging && count == HISTORY; }

  // Whether this reading would mean something. The caller then reads again,
  // for longer, so noise does not wake the frame.
  bool suspicious(int mv, int64_t now) const {
    if (!mv || count < 3) return false;
    if (!charging) return mv >= level() + step();
    if (now - since > GIVE_UP_HOURS * 3600) return true;
    if (mv <= level() - step()) return true;
    // A full cell takes next to no current, so there may be no step when the
    // cable comes out, only a slow sag.
    return full ? mv <= FULL_MV - 2 * STEP_MV : mv >= FULL_MV || mv <= first - STEP_MV;
  }

  // Takes one reading and says what it means. 0 mV is no battery.
  Event take(int mv, int64_t now) {
    if (!mv) {
      *this = Watch{};
      return NOTHING;
    }
    if (!suspicious(mv, now)) {
      remember(mv);
      return NOTHING;
    }
    if (charging && !full && mv >= FULL_MV && mv > level() - STEP_MV && now - since <= GIVE_UP_HOURS * 3600) {
      full = true;
      remember(mv);
      return FILLED;
    }
    int from = level();
    charging = !charging;
    full = false;
    lift = charging ? int16_t(std::min(mv - from, 60)) : 0;
    first = int16_t(mv);
    since = now;
    count = 0;  // the old level says nothing about the new one
    remember(mv);
    return charging ? STARTED : STOPPED;
  }

  // The cell's own voltage: what the level should be read from.
  int cell(int mv) const { return charging && !full ? mv - lift : mv; }
};

// Whether charging that ended after this long, short of full, may have been
// the charger's timer and not the cable coming out. The two look the same.
inline bool timedOut(int64_t seconds) {
  return seconds >= TIMER_HOURS * 0.86f * 3600 && seconds <= TIMER_HOURS * 1.18f * 3600;
}

// Hours of charging left until that is enough, at `percent` in a cell of `mAh`.
inline float hoursLeft(int percent, int mAh) { return (ENOUGH_PERCENT - percent) / 100.0f * mAh / CHARGE_MA; }

}  // namespace charge
