// The collage renderer for the standalone frame: birds and counts in, panel
// pixels out. Portable C++ with no Arduino dependencies, so the same code
// runs on the PC (tools/render_host.cpp) and on the ESP32.
//
// Layout follows upstream AvianVisitors: tile areas from call counts
// (renderCollage in apt.js), then the same silhouette-nesting spiral packer
// (maskPack). Artwork, silhouettes and name labels come from the asset pack
// that tools/build_pack.py captures from upstream's frontend.
#pragma once

#include <cstddef>
#include <cstdint>

namespace collage {

constexpr int WIDTH = 1200;
constexpr int HEIGHT = 1600;
constexpr size_t FRAME_BYTES = WIDTH * HEIGHT / 2;

struct Bird {
  const char *sci;  // scientific name, as BirdWeather reports it
  uint32_t count;
};

struct Options {
  bool names = true;         // draw each bird's name
  bool title = true;
  bool eyebrow = true;       // the small "Avian Visitors" line above the headline
  uint32_t seed = 1;         // picks which birds show their flight pose
  const char *footer = nullptr;  // one small line under the collage (ASCII), or none
  float saturation = 0.6f;   // ink saturation, as upstream's `saturation`
  float opening = 0.95f;     // content height as a fraction of the panel
  float collageWidth = 0.9f; // collage width as a fraction of the opening
  float shiftDown = 0;       // moves the opening and everything in it down, in pixels

  // Upstream's layout for its frame: an A4 frame whose mat has an A5 window.
  // Everything is drawn inside that window. The printed spacers centre the
  // glass in the frame, but the picture area is not centred on the glass (a
  // 3 mm border at the top, 11.3 mm at the ribbon), so the window's middle is
  // 4.15 mm, 25 pixels, below the picture's.
  void behindA5Mat() {
    opening = 0.7071f;
    collageWidth = 0.66f;
    shiftDown = 25;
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

}  // namespace collage
