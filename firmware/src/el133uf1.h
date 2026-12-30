// 13.3" Spectra 6 e-paper (E Ink EL133UF1, Seeed T133A01) on Seeed's XIAO
// ePaper Display Board EE02.
#pragma once

#include <Arduino.h>

namespace el133uf1 {

constexpr int WIDTH = 1200;
constexpr int HEIGHT = 1600;
constexpr size_t FRAME_BYTES = WIDTH * HEIGHT / 2;

// Draws one full frame and leaves the panel in deep sleep. `pixels` is
// FRAME_BYTES of controller colour codes, row-major from the top-left, two
// pixels per byte with the left pixel in the high nibble. Returns false if the
// panel did not respond; the previous image then stays on the glass.
bool show(const uint8_t *pixels);

// What the last show() did, or the step it stopped at.
const char *lastReport();

// Looks whether the panel's power was off during the sleep that just ended.
// Call it first thing after a wake, before anything else here.
void noteSleep();

// What noteSleep() and show() found the panel's power to be, for the report.
String powerReport();

// Reports what the panel's BUSY line does through power-on and reset, to tell
// a panel that is not answering from one that is not there.
void probe(Print &out);

// Cuts the board's switched 3.3 V rail, which feeds the panel, and keeps it
// off through deep sleep. The picture stays; show() turns the rail back on. So
// does waking up: call this before every sleep, however short the wake.
void powerDown();

}  // namespace el133uf1
