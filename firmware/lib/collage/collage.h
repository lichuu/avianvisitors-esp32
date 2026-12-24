// The collage renderer for the standalone frame: birds and counts in, panel
// pixels out. Portable C++ with no Arduino dependencies, so the same code
// runs on the PC (tools/render_host.cpp) and on the ESP32.
//
// Layout follows upstream AvianVisitors: tile areas from call counts
// (renderCollage in apt.js), then the same silhouette-nesting spiral packer
// (maskPack). Artwork, silhouettes and name labels come from the asset pack
// that tools/build_pack.py captures from upstream's frontend.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace collage {

constexpr int WIDTH = 1200;
constexpr int HEIGHT = 1600;
constexpr size_t FRAME_BYTES = WIDTH * HEIGHT / 2;

struct Bird {
  const char *sci;  // scientific name, as BirdWeather reports it
  uint32_t count;
  bool isNew = false;  // sparkles: small glints stand round it
};

struct Options {
  bool names = true;         // draw each bird's name
  bool title = true;
  bool eyebrow = true;       // the small "Avian Visitors" line above the headline
  bool year = false;         // the New Year's Day headline, if the pack has it
  uint32_t seed = 1;         // picks which birds show their flight pose
  const char *footer = nullptr;  // one small line under the collage (ASCII), or none
  // 0 to 100 draws a battery that full, -1 none. It is tiny and in the
  // window's bottom right corner, out of the way; while charging it is large,
  // with a bolt, and stands above the footer line.
  int battery = -1;
  bool charging = false;
  float saturation = 0.6f;   // ink saturation, as upstream's `saturation`
  float opening = 0.95f;     // content height as a fraction of the panel
  float collageWidth = 0.9f; // collage width as a fraction of the opening
  float size = 1;            // everything but the footer, larger or smaller; it stops short of the window's edges
  float shiftDown = 0;       // moves the opening and everything in it down, in pixels
  float shiftRight = 0;      // and to the right
  bool outline = false;      // draw a thin line just inside the measured mat window
  int window[4] = {0, WIDTH, 0, HEIGHT};  // that window: left, right, top, bottom, in pixels

  // The layout for an A4 frame with a mat in it, inside the mat's window, whose
  // edges are given in panel pixels as read on alignScreen()'s rulers. The
  // picture is centred in the window and shrinks with a smaller one.
  //
  // The window of a mat sold for A5 is smaller than A5, so that it covers the
  // print's edges. The one these numbers come from, measured with the panel
  // behind it, is 140.5 x 202.5 mm (832 x 1198 px). Its middle is 10 px left of
  // the panel's and 11 px below it.
  void behindMat(int left = 174, int right = 1006, int top = 212, int bottom = 1410) {
    float fit = std::clamp(std::min((right - left) / 832.0f, (bottom - top) / 1198.0f), 0.6f, 1.05f);
    opening = 0.675f * fit;  // leaves 10 mm clear at the top and bottom of that window
    collageWidth = 0.838f;   // upstream's is 0.66; the names are easier to read at this size
    shiftRight = (left + right - WIDTH) / 2.0f;
    shiftDown = (top + bottom - HEIGHT) / 2.0f;
    window[0] = left, window[1] = right, window[2] = top, window[3] = bottom;
  }
};

// The pack layout this code reads.
constexpr int PACK_FORMAT = 1;

// True if `data` is a pack this code can read.
bool validPack(const uint8_t *data, size_t len);

// The pack's 16-byte identity: two packs with the same contents share it.
const uint8_t *packId(const uint8_t *pack);

// True if the pack has artwork for this species.
bool drawable(const uint8_t *pack, const char *sci);

// Renders the collage into `frame` (FRAME_BYTES of panel colour codes, rows
// from the top-left, two pixels per byte, left pixel in the high nibble).
// Birds the pack cannot draw are skipped; none at all draws the empty-nest
// card. Returns the number of birds drawn, or -1 if memory ran out.
int render(const uint8_t *pack, const Bird *birds, int count, const Options &options, uint8_t *frame);

// Fills `frame` with the pack's setup instructions; false if the pack is damaged.
bool setupScreen(const uint8_t *pack, uint8_t *frame);

// Fills `frame` with two numbered rulers, one across the middle and one down
// it, for finding where a mat's window sits over the panel: each edge of the
// window crosses a ruler at a number. One ruler unit is RULER_UNIT pixels,
// counted from the left and from the top. False if memory ran out.
constexpr int RULER_UNIT = 10;
bool alignScreen(const uint8_t *pack, uint8_t *frame);

}  // namespace collage
