#include "collage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_SUPPORT_ZLIB
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#include "stb_image.h"

namespace collage {
namespace {

// ---- pack format (written by tools/build_pack.py) ---------------------------
//
// header   "AVPK" u16 version, sprites, collageW, collageH (css px)
//          f32 xBias, yBias, countExp, smallFloor; u8 pad, dsf; u8 paper[3], ink[3]
//          u8 id[16]: a digest of the contents
// blobs    5 x (u32 offset, length): title image, empty-nest image, setup
//          screen, title image without its small first line, footer font
// index    sprites x (char slug[40], u32 offset), sorted by slug; "<slug>-2" is
//          the flight pose. "~year" and "~year-headline" are not birds but
//          title images, with and without the small first line
// sprite   u16 artW, artH (aspect), maskW, maskH, maskBytes; u8 labels
//          mask bits (row-major, MSB first)
//          labels x (u32 length, label)
//          image
// label    f32 tileW, tileH (the bird's size when captured), dx, dy, w, h (the
//          ink's box relative to the bird's top-left; all css px)
//          u16 inkW, inkH (bitmap px); u32 alphaBytes; u16 cells
//          cells x 4 i16 (boxes to keep clear, quarter css px); alpha
// image    u16 w, h; u32 jpegBytes, alphaBytes; jpeg; alpha
// alpha    u8 bits per pixel (1, 2 or 4), then a zlib stream of rows packed
//          from the most significant bit, each padded to a byte
// screen   a zlib stream of a whole frame of panel pixels
// font     u16 glyphs, stripW, stripH, lineHeight (panel px)
//          glyphs x (u8 char, i8 xOffset, yOffset, u8 w, h, advance, u16 stripX)
//          u32 alphaBytes; alpha of one strip holding every glyph side by side

constexpr size_t HEADER_BYTES = 52, BLOB_TABLE_BYTES = 40, INDEX_ENTRY_BYTES = 44;
constexpr int GRID_STRIDE = 4;      // upstream's occupancy cell, css px
constexpr int LABEL_PAD = 1;        // upstream's COLLAGE_LABEL_PAD
constexpr float FLY_PROBABILITY = 0.15f;
// Upstream display.py: title height and title-to-collage gap, as fractions of
// the opening's height. The headline alone is as tall as it is in the full title.
constexpr float TITLE_HEIGHT = 0.065f, HEADLINE_HEIGHT = 0.036f, TITLE_GAP = 0.1f;
constexpr float FOOTER_GAP = 24;  // panel px between the collage and the footer line

template <typename T>
T get(const uint8_t *p) {
  T value;
  memcpy(&value, p, sizeof value);
  return value;
}

struct Header {
  int sprites, collageW, collageH, pad, dsf;
  float xBias, yBias, countExp, smallFloor;
  uint8_t paper[3], ink[3];
  explicit Header(const uint8_t *p)
      : sprites(get<uint16_t>(p + 6)), collageW(get<uint16_t>(p + 8)), collageH(get<uint16_t>(p + 10)),
        pad(p[28]), dsf(p[29]), xBias(get<float>(p + 12)), yBias(get<float>(p + 16)),
        countExp(get<float>(p + 20)), smallFloor(get<float>(p + 24)) {
    memcpy(paper, p + 30, 3);
    memcpy(ink, p + 33, 3);
  }
};

struct ImageRecord {
  int w = 0, h = 0;
  const uint8_t *jpeg = nullptr, *alpha = nullptr;
  uint32_t jpegBytes = 0, alphaBytes = 0;
  explicit ImageRecord(const uint8_t *p)
      : w(get<uint16_t>(p)), h(get<uint16_t>(p + 2)), jpeg(p + 12), alpha(p + 12 + get<uint32_t>(p + 4)),
        jpegBytes(get<uint32_t>(p + 4)), alphaBytes(get<uint32_t>(p + 8)) {}
  ImageRecord() = default;
};

struct LabelRecord {
  float tileW, tileH, dx, dy, w, h;
  int inkW, inkH, cells;
  uint32_t alphaBytes;
  const uint8_t *cellData, *alpha;
  explicit LabelRecord(const uint8_t *p)
      : tileW(get<float>(p)), tileH(get<float>(p + 4)), dx(get<float>(p + 8)), dy(get<float>(p + 12)),
        w(get<float>(p + 16)), h(get<float>(p + 20)), inkW(get<uint16_t>(p + 24)),
        inkH(get<uint16_t>(p + 26)), cells(get<uint16_t>(p + 32)), alphaBytes(get<uint32_t>(p + 28)),
        cellData(p + 34),
        alpha(cellData + cells * 8) {}
};

struct Sprite {
  int artW, artH, maskW, maskH, labels;
  const uint8_t *mask, *label[3];
  ImageRecord art;
  explicit Sprite(const uint8_t *p)
      : artW(get<uint16_t>(p)), artH(get<uint16_t>(p + 2)), maskW(get<uint16_t>(p + 4)),
        maskH(get<uint16_t>(p + 6)), labels(std::min<int>(p[10], 3)), mask(p + 11) {
    const uint8_t *at = mask + get<uint16_t>(p + 8);
    for (int i = 0; i < p[10]; i++) {
      if (i < 3) label[i] = at + 4;
      at += 4 + get<uint32_t>(at);
    }
    art = ImageRecord(at);
  }
};

const uint8_t *blob(const uint8_t *pack, int which) {
  return pack + get<uint32_t>(pack + HEADER_BYTES + which * 8);
}

// Upstream's slugify: lowercase, runs of anything else become one dash.
void slugify(const char *sci, char out[40], bool flight) {
  size_t n = 0;
  bool dash = false;
  for (const char *c = sci; *c && n < 36; c++) {
    char lower = (*c >= 'A' && *c <= 'Z') ? *c + 32 : *c;
    if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9')) {
      if (dash && n) out[n++] = '-';
      dash = false;
      out[n++] = lower;
    } else {
      dash = true;
    }
  }
  if (flight) {
    out[n++] = '-';
    out[n++] = '2';
  }
  memset(out + n, 0, 40 - n);
}

// What the index has under a name padded with zeros to 40 bytes, or null.
const uint8_t *find(const uint8_t *pack, const char slug[40]) {
  const uint8_t *index = pack + HEADER_BYTES + BLOB_TABLE_BYTES;
  int low = 0, high = Header(pack).sprites - 1;
  while (low <= high) {
    int mid = (low + high) / 2;
    const uint8_t *entry = index + mid * INDEX_ENTRY_BYTES;
    int order = memcmp(slug, entry, 40);
    if (order == 0) return pack + get<uint32_t>(entry + 40);
    if (order < 0) high = mid - 1;
    else low = mid + 1;
  }
  return nullptr;
}

const uint8_t *findSprite(const uint8_t *pack, const char *sci, bool flight) {
  char slug[40];
  slugify(sci, slug, flight);
  return find(pack, slug);
}

// Decodes an alpha blob to one 0..15 byte per pixel; null if memory ran out
// or the blob is damaged. The caller frees it.
uint8_t *unpackAlpha(const uint8_t *blob, uint32_t bytes, int w, int h) {
  int bits = blob[0], perByte = 8 / bits, rowBytes = (w + perByte - 1) / perByte;
  uint8_t *packed = static_cast<uint8_t *>(malloc(size_t(rowBytes) * h));
  uint8_t *out = static_cast<uint8_t *>(malloc(size_t(w) * h));
  bool ok = packed && out &&
            stbi_zlib_decode_buffer(reinterpret_cast<char *>(packed), rowBytes * h,
                                    reinterpret_cast<const char *>(blob + 1), bytes - 1) == rowBytes * h;
  if (ok) {
    int levels = (1 << bits) - 1;
    for (int y = 0; y < h; y++) {
      for (int x = 0; x < w; x++) {
        int value = packed[y * rowBytes + x / perByte] >> (8 - bits - (x % perByte) * bits) & levels;
        out[y * w + x] = value * 15 / levels;
      }
    }
  }
  free(packed);
  if (!ok) {
    free(out);
    out = nullptr;
  }
  return out;
}

// ---- layout ----------------------------------------------------------------

struct Box {
  float x0, y0, x1, y1;
};

struct Tile {
  Sprite sprite;
  float score = 0, area = 0, aspect = 1, w = 0, h = 0, x = 0, y = 0;
  bool placed = false;
  std::vector<uint16_t> cells;  // silhouette cells that are on: x, y pairs
  const uint8_t *label = nullptr;
  float labelScale = 1;
  float labelX = 0, labelY = 0; // the label's origin, relative to the tile's top-left
  Box labelBox{};               // likewise
  bool isNew = false;           // sparkles
  std::vector<Box> glints;      // the room each glint takes, likewise
  const uint8_t *measured = nullptr;  // the label `pen` was measured on
  float pen = 0;                // the width of its pen line as captured, css px
  explicit Tile(const uint8_t *p) : sprite(p) {}
};

// Upstream's tuning(n).
struct Tuning {
  float budget, minArea;
  explicit Tuning(int n)
      : budget(n <= 4 ? 0.46f : n <= 12 ? 0.40f : n <= 24 ? 0.34f : 0.28f),
        minArea(n <= 8 ? 0.0100f : n <= 20 ? 0.0075f : 0.0055f) {}
};

float strokeWidth(const uint8_t *alpha, int w, int h);

// Upstream sizes a small bird's name for a screen; on the panel it is too fine
// to read. A name whose pen line would be thinner than this (css px) is drawn
// larger, up to MAX_LIFT times, so small names grow and large ones stay put.
constexpr float MIN_PEN = 1.0f, MAX_LIFT = 1.3f;

// Upstream draws a label afresh for every tile size. The pack has it at a few
// sizes; take the nearest and scale it with the bird.
void assignLabel(Tile &t, bool names) {
  t.label = nullptr;
  if (!names) return;
  float best = 1e9f;
  for (int i = 0; i < t.sprite.labels; i++) {
    float distance = fabsf(logf(t.w / LabelRecord(t.sprite.label[i]).tileW));
    if (distance < best) {
      best = distance;
      t.label = t.sprite.label[i];
    }
  }
  if (!t.label) return;
  LabelRecord l(t.label);
  float s = t.w / l.tileW;
  if (t.measured != t.label) {
    t.measured = t.label;
    t.pen = 0;
    if (uint8_t *alpha = unpackAlpha(l.alpha, l.alphaBytes, l.inkW, l.inkH)) {
      t.pen = strokeWidth(alpha, l.inkW, l.inkH) * l.w / l.inkW;
      free(alpha);
    }
  }
  float lift = t.pen > 0 ? std::clamp(MIN_PEN / (t.pen * s), 1.0f, MAX_LIFT) : 1;
  t.labelScale = s * lift;
  // A lifted name grows away from its bird, so it does not run over it.
  float midX = (l.dx + l.w / 2) * s, midY = (l.dy + l.h / 2) * s;
  float awayX = midX - t.w / 2, awayY = midY - t.h / 2, away = hypotf(awayX, awayY);
  if (away > 0) {
    awayX /= away;
    awayY /= away;
    float grown = (lift - 1) * s * (fabsf(awayX) * l.w + fabsf(awayY) * l.h) / 2;
    midX += awayX * grown;
    midY += awayY * grown;
  }
  float w = l.w * t.labelScale, h = l.h * t.labelScale;
  t.labelX = midX - w / 2;
  t.labelY = midY - h / 2;
  t.labelBox = {t.labelX, t.labelY, t.labelX + w, t.labelY + h};
}

// Calls visit(box) for each piece of a bird's silhouette and then of its name,
// relative to the tile's top-left. Stops, and returns true, once visit does.
template <typename F>
bool eachPiece(const Tile &t, F visit) {
  float sx = t.w / t.sprite.maskW, sy = t.h / t.sprite.maskH;
  for (size_t i = 0; i < t.cells.size(); i += 2) {
    float x = t.cells[i], y = t.cells[i + 1];
    if (visit(Box{x * sx, y * sy, (x + 1) * sx, (y + 1) * sy}, false)) return true;
  }
  if (!t.label) return false;
  LabelRecord l(t.label);
  float s = t.labelScale;
  for (int i = 0; i < l.cells; i++) {
    const uint8_t *c = l.cellData + i * 8;
    if (visit(Box{t.labelX + (get<int16_t>(c) / 4.0f - l.dx) * s, t.labelY + (get<int16_t>(c + 2) / 4.0f - l.dy) * s,
                  t.labelX + (get<int16_t>(c + 4) / 4.0f - l.dx) * s, t.labelY + (get<int16_t>(c + 6) / 4.0f - l.dy) * s}, true)) {
      return true;
    }
  }
  return false;
}

// A new bird sparkles: a few glints of different sizes stand round it, each as
// close to the bird as it can be, clear of the lettering and of the others.
// Directions are in degrees, clockwise from the right; the sizes, in css px,
// are for a bird GLINT_BIRD across, and smaller for a smaller one.
struct Glint {
  float direction, size;
};
constexpr Glint GLINTS[] = {{-48, 16}, {-112, 11}, {-168, 13}, {128, 11}, {68, 13}, {8, 11}};
constexpr float GLINT_BIRD = 130, GLINT_SMALLEST = 0.75f, GLINT_MARGIN = 3;
constexpr float GLINT_REACH = 16;  // how far from the bird one may stand, to get past a name

void placeGlints(Tile &t) {
  t.glints.clear();
  if (!t.isNew) return;
  float shrink = std::clamp(t.w / GLINT_BIRD, GLINT_SMALLEST, 1.0f);
  float turned = int(t.cells.size() * 7 % 41) - 20;  // so that no two birds have the same ring
  for (const Glint &glint : GLINTS) {
    float half = glint.size * shrink / 2 + GLINT_MARGIN;
    bool found = false;
    for (int aside : {0, 9, -9, 18, -18, 27, -27}) {  // where a name is in the way, a little to one side
      float angle = (glint.direction + turned + aside) * float(M_PI) / 180, dx = cosf(angle), dy = sinf(angle);
      float left = -1;  // where this direction leaves the bird
      for (float r = 0; r < t.w + t.h && (left < 0 || r <= left + GLINT_REACH); r += 2) {
        float x = t.w / 2 + r * dx, y = t.h / 2 + r * dy;
        Box room{x - half, y - half, x + half, y + half};
        auto meets = [&](const Box &b) { return b.x0 < room.x1 && b.x1 > room.x0 && b.y0 < room.y1 && b.y1 > room.y0; };
        bool onBird = false;
        bool taken = eachPiece(t, [&](const Box &b, bool lettering) { return meets(b) && (onBird = !lettering, true); });
        if (onBird) {
          left = -1;
          continue;
        }
        if (left < 0) left = r;
        if (taken || std::any_of(t.glints.begin(), t.glints.end(), meets)) continue;
        t.glints.push_back(room);
        found = true;
        break;
      }
      if (found) break;
    }
  }
}

// Everything a tile draws, relative to its top-left: the bird, its name, its glints.
Box extent(const Tile &t) {
  Box all{0, 0, t.w, t.h};
  auto include = [&](const Box &b) {
    all = {std::min(all.x0, b.x0), std::min(all.y0, b.y0), std::max(all.x1, b.x1), std::max(all.y1, b.y1)};
  };
  if (t.label) include(t.labelBox);
  for (const Box &b : t.glints) include(b);
  return all;
}

// Upstream's maskPack: place the largest tile in the centre, then spiral each
// next one outward and keep the free spot nearest the cluster's centre of mass.
class Packer {
 public:
  Packer(int W, int H, float xBias, float yBias, int pad)
      : W_(W), H_(H), gw_((W + GRID_STRIDE - 1) / GRID_STRIDE + 2), gh_((H + GRID_STRIDE - 1) / GRID_STRIDE + 2),
        xBias_(xBias), yBias_(yBias), pad_(pad), grid_(gw_ * gh_) {}

  void pack(std::vector<Tile *> &tiles) {
    std::stable_sort(tiles.begin(), tiles.end(), [](Tile *a, Tile *b) { return a->w * a->h > b->w * b->h; });
    std::fill(grid_.begin(), grid_.end(), 0);
    seed_ = 0x9E3779B9u;
    float cx = W_ / 2.0f, cy = H_ / 2.0f;
    float massX = 0, massY = 0, mass = 0;
    for (size_t i = 0; i < tiles.size(); i++) {
      Tile &t = *tiles[i];
      bool found = false;
      float bestX = 0, bestY = 0;
      if (i == 0) {
        bestX = cx - t.w / 2;
        bestY = cy - t.h / 2;
        found = true;
      } else {
        float comX = massX / mass, comY = massY / mass;
        float bestCost = 1e30f;
        float step = std::max<float>(GRID_STRIDE, std::min(t.w, t.h) * 0.05f);
        float maxR = std::max(W_, H_), foundRing = -1;
        float phase = random() * 2 * float(M_PI);
        for (float r = 0; r <= maxR; r += step) {
          if (foundRing >= 0 && r > foundRing + step * 2) break;
          int samples = std::max(36, int(r / 1.6f));
          for (int k = 0; k < samples; k++) {
            float theta = phase + float(k) / samples * 2 * float(M_PI);
            float px = cx + r * xBias_ * cosf(theta) - t.w / 2;
            float py = cy + r * yBias_ * sinf(theta) - t.h / 2;
            if (offGrid(t, px, py) || collides(t, px, py)) continue;
            float cost = hypotf((px + t.w / 2 - comX) / xBias_, (py + t.h / 2 - comY) / yBias_) +
                         random() * step * 0.5f;
            if (cost < bestCost) {
              bestCost = cost;
              bestX = px;
              bestY = py;
              found = true;
            }
          }
          if (found && foundRing < 0) foundRing = r;
        }
      }
      t.placed = found;
      if (!found) continue;
      t.x = bestX;
      t.y = bestY;
      stamp(t);
      float a = t.w * t.h;
      massX += (t.x + t.w / 2) * a;
      massY += (t.y + t.h / 2) * a;
      mass += a;
    }
  }

 private:
  struct Range {
    int x0, y0, x1, y1;
  };

  // Upstream's seeded generator, so the same tiles pack the same way.
  float random() {
    seed_ = uint64_t(seed_) * 16807 % 2147483647;
    return seed_ / 2147483647.0f;
  }

  Range range(float x0, float y0, float x1, float y1) const {
    Range r{int(x0 / GRID_STRIDE), int(y0 / GRID_STRIDE), int(x1 / GRID_STRIDE), int(y1 / GRID_STRIDE)};
    r.x0 = std::max(r.x0, 0);
    r.y0 = std::max(r.y0, 0);
    r.x1 = std::min(r.x1, gw_ - 1);
    r.y1 = std::min(r.y1, gh_ - 1);
    return r;
  }

  template <typename F>
  void eachRange(const Tile &t, float tx, float ty, F visit) const {
    auto placed = [&](const Box &b, bool lettering) {
      return visit(range(tx + b.x0, ty + b.y0, tx + b.x1, ty + b.y1), lettering ? std::min(pad_, LABEL_PAD) : pad_);
    };
    if (eachPiece(t, placed)) return;
    for (const Box &b : t.glints) {
      if (placed(b, true)) return;
    }
  }

  bool collides(const Tile &t, float tx, float ty) const {
    bool hit = false;
    eachRange(t, tx, ty, [&](Range r, int) {
      for (int gy = r.y0; gy <= r.y1 && !hit; gy++) {
        for (int gx = r.x0; gx <= r.x1; gx++) {
          if (grid_[gy * gw_ + gx]) {
            hit = true;
            break;
          }
        }
      }
      return hit;
    });
    return hit;
  }

  // Marks the tile's footprint, grown by a margin so neighbours keep a gap.
  void stamp(const Tile &t) {
    eachRange(t, t.x, t.y, [&](Range r, int pad) {
      for (int gy = std::max(r.y0 - pad, 0); gy <= std::min(r.y1 + pad, gh_ - 1); gy++) {
        memset(&grid_[gy * gw_ + std::max(r.x0 - pad, 0)], 1,
               std::min(r.x1 + pad, gw_ - 1) - std::max(r.x0 - pad, 0) + 1);
      }
      return false;
    });
  }

  bool offGrid(const Tile &t, float tx, float ty) const {
    Box b = extent(t);
    return tx + b.x0 < 0 || ty + b.y0 < 0 || tx + b.x1 > W_ || ty + b.y1 > H_;
  }

  int W_, H_, gw_, gh_;
  float xBias_, yBias_;
  int pad_;
  std::vector<uint8_t> grid_;
  uint32_t seed_ = 0;
};

Box clusterBounds(const std::vector<Tile *> &tiles) {
  Box b{1e9f, 1e9f, -1e9f, -1e9f};
  for (const Tile *t : tiles) {
    if (!t->placed) continue;
    Box all = extent(*t);
    b.x0 = std::min(b.x0, t->x + all.x0);
    b.y0 = std::min(b.y0, t->y + all.y0);
    b.x1 = std::max(b.x1, t->x + all.x1);
    b.y1 = std::max(b.y1, t->y + all.y1);
  }
  return b;
}

// Upstream's renderCollage: areas from counts, pack, and shrink until
// everything fits the collage box. Returns the cluster's bounds.
Box layout(const Header &head, std::vector<Tile> &tiles, std::vector<uint32_t> counts, bool names) {
  // shoot.py floors the rarest counts so no bird is drawn too small to read.
  float most = *std::max_element(counts.begin(), counts.end());
  float floor = most * head.smallFloor;
  Tuning tuning(tiles.size());
  float viewport = float(head.collageW) * head.collageH;
  float budget = viewport * tuning.budget, minArea = viewport * tuning.minArea;

  float scores = 0;
  for (size_t i = 0; i < tiles.size(); i++) {
    float n = std::max(1.0f, float(counts[i]));
    if (n < floor) n = std::max(1.0f, roundf(floor));
    tiles[i].score = powf(n, head.countExp);
    tiles[i].aspect = float(tiles[i].sprite.artW) / tiles[i].sprite.artH;
    scores += tiles[i].score;
  }
  float total = 0, fixed = 0;
  for (Tile &t : tiles) {
    t.area = std::max(minArea, budget * t.score / scores);
    total += t.area;
    if (t.area <= minArea + 1e-9f) fixed += t.area;
  }
  if (total > budget) {
    // Squeeze the overshoot out of the larger tiles; the floor stays intact.
    // When the floored tiles alone nearly fill the budget, that would shrink the
    // most-heard birds to nothing (upstream issue #119), so scale everything.
    float flexible = total - fixed;
    size_t flexCount = std::count_if(tiles.begin(), tiles.end(), [&](const Tile &t) { return t.area > minArea + 1e-9f; });
    if (budget - fixed < flexCount * minArea) {
      for (Tile &t : tiles) t.area *= budget / total;
    } else {
      float shrink = flexible > 0 ? std::min(1.0f, (budget - fixed) / flexible) : 1;
      for (Tile &t : tiles) {
        if (t.area > minArea + 1e-9f) t.area *= shrink;
      }
    }
  }
  std::vector<Tile *> order;
  for (Tile &t : tiles) {
    t.w = sqrtf(t.area * t.aspect);
    t.h = t.w / t.aspect;
    assignLabel(t, names);
    placeGlints(t);
    order.push_back(&t);
  }

  float W = head.collageW, H = head.collageH;
  Packer packer(head.collageW, head.collageH, head.xBias, head.yBias, head.pad);
  packer.pack(order);
  Box b = clusterBounds(order);
  for (int pass = 0; pass < 10; pass++) {
    bool missing = std::any_of(order.begin(), order.end(), [](Tile *t) { return !t->placed; });
    bool overflow = b.x0 < 0 || b.y0 < 0 || b.x1 > W || b.y1 > H;
    if (!missing && !overflow) break;
    float scale = 0.93f;
    if (overflow) {
      scale = std::min({scale, W * 0.96f / std::max(b.x1 - b.x0, W * 0.96f),
                        H * 0.94f / std::max(b.y1 - b.y0, H * 0.94f)});
    }
    for (Tile *t : order) {
      t->w *= scale;
      t->h *= scale;
      assignLabel(*t, names);
      placeGlints(*t);
    }
    packer.pack(order);
    b = clusterBounds(order);
  }
  return b;
}

// ---- drawing ---------------------------------------------------------------

// Lettering is laid down as solid black, not blended and dithered. The panel
// has no greys: a thin stroke that is partly paper comes out as a scatter of
// dots, and small type disappears. (Upstream makes the same swap for its frame.)
// A pixel counts as lettering once this much of it is covered, out of 256.
constexpr uint32_t SOLID_COVER = 88;
constexpr uint16_t SOLID_INK = 0;   // this canvas value is never dithered: see dither()

struct Canvas {
  uint16_t *px;  // RGB565: a full RGB canvas would not leave room in 8 MB of PSRAM
  void fill(const uint8_t rgb[3]) {
    std::fill(px, px + WIDTH * HEIGHT, uint16_t((rgb[0] >> 3) << 11 | (rgb[1] >> 2) << 5 | rgb[2] >> 3));
  }
};

// Draws a source image scaled into (dx, dy, dw, dh). `rgb` is 3 bytes per
// pixel, or null to draw `ink` everywhere; `alpha` is one 0..15 byte per pixel.
// Shrinking averages the source pixels each panel pixel covers.
void draw(Canvas &canvas, const uint8_t *rgb, const uint8_t *alpha, int sw, int sh, float dx, float dy,
          float dw, float dh, const uint8_t ink[3]) {
  if (dw < 1 || dh < 1) return;
  float stepX = sw / dw, stepY = sh / dh;
  int x0 = std::max(0, int(floorf(dx))), x1 = std::min(WIDTH, int(ceilf(dx + dw)));
  int y0 = std::max(0, int(floorf(dy))), y1 = std::min(HEIGHT, int(ceilf(dy + dh)));
  for (int y = y0; y < y1; y++) {
    int sy0 = std::clamp(int((y - dy) * stepY), 0, sh - 1);
    int sy1 = std::clamp(int(ceilf((y + 1 - dy) * stepY)), sy0 + 1, sh);
    for (int x = x0; x < x1; x++) {
      int sx0 = std::clamp(int((x - dx) * stepX), 0, sw - 1);
      int sx1 = std::clamp(int(ceilf((x + 1 - dx) * stepX)), sx0 + 1, sw);
      uint32_t sum[3] = {0, 0, 0}, weight = 0;
      for (int sy = sy0; sy < sy1; sy++) {
        for (int sx = sx0; sx < sx1; sx++) {
          uint32_t a = alpha[sy * sw + sx];
          if (!a) continue;
          const uint8_t *c = rgb ? rgb + (sy * sw + sx) * 3 : ink;
          sum[0] += a * c[0];
          sum[1] += a * c[1];
          sum[2] += a * c[2];
          weight += a;
        }
      }
      if (!weight) continue;
      uint32_t cover = weight * 256 / (15 * (sy1 - sy0) * (sx1 - sx0));  // 0..256
      uint16_t &out = canvas.px[y * WIDTH + x];
      if (!rgb) {
        if (cover >= SOLID_COVER) out = SOLID_INK;
        continue;
      }
      uint32_t r = (out >> 11) << 3, g = ((out >> 5) & 63) << 2, b = (out & 31) << 3;
      r = (sum[0] / weight * cover + r * (256 - cover)) >> 8;
      g = (sum[1] / weight * cover + g * (256 - cover)) >> 8;
      b = (sum[2] / weight * cover + b * (256 - cover)) >> 8;
      out = uint16_t((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
    }
  }
}

bool drawImage(Canvas &canvas, const ImageRecord &image, float dx, float dy, float dw, float dh) {
  int w, h, channels;
  uint8_t *rgb = stbi_load_from_memory(image.jpeg, image.jpegBytes, &w, &h, &channels, 3);
  uint8_t *alpha = unpackAlpha(image.alpha, image.alphaBytes, image.w, image.h);
  bool ok = rgb && alpha && w == image.w && h == image.h;
  if (ok) draw(canvas, rgb, alpha, w, h, dx, dy, dw, dh, nullptr);
  free(alpha);
  stbi_image_free(rgb);
  return ok;
}

// A small label comes out of the shrink one pixel wide, broken wherever a
// stroke runs between two pixels. One whose pen line would be thinner than
// this (panel pixels) is traced at a lower cover instead, which keeps the line
// whole. (Widening it as well, even by a pixel, fills the letters in.)
constexpr float MIN_STROKE = 2.6f;
constexpr uint32_t THIN_COVER = 40;   // out of 256, like SOLID_COVER

// The width of the pen line in a label's own pixels: inked area over half its
// outline, which for a line of width w and length L is wL / L. The area counts
// partial cover; the outline counts the sides where ink meets blank.
float strokeWidth(const uint8_t *alpha, int w, int h) {
  uint32_t cover = 0, sides = 0;
  auto inked = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && alpha[y * w + x] >= 8; };
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      cover += alpha[y * w + x];
      if (!inked(x, y)) continue;
      sides += !inked(x - 1, y) + !inked(x + 1, y) + !inked(x, y - 1) + !inked(x, y + 1);
    }
  }
  return sides ? 2.0f * cover / 15 / sides : 1;
}

bool drawLabel(Canvas &canvas, const LabelRecord &label, float dx, float dy, float dw, float dh,
               const uint8_t ink[3]) {
  int sw = label.inkW, sh = label.inkH;
  if (dw < 1 || dh < 1) return true;
  uint8_t *alpha = unpackAlpha(label.alpha, label.alphaBytes, sw, sh);
  if (!alpha) return false;
  float stroke = strokeWidth(alpha, sw, sh) * dw / sw;
#ifdef COLLAGE_DEBUG
  fprintf(stderr, "label at %.0f,%.0f %.0fx%.0f: stroke %.2f panel px\n", dx, dy, dw, dh, stroke);
#endif
  if (stroke >= MIN_STROKE) {
    draw(canvas, nullptr, alpha, sw, sh, dx, dy, dw, dh, ink);
    free(alpha);
    return true;
  }
  // Trace the line wherever it covers even a little of a pixel.
  float stepX = sw / dw, stepY = sh / dh;
  int x0 = std::max(0, int(floorf(dx))), x1 = std::min(WIDTH, int(ceilf(dx + dw)));
  int y0 = std::max(0, int(floorf(dy))), y1 = std::min(HEIGHT, int(ceilf(dy + dh)));
  for (int y = y0; y < y1; y++) {
    int sy0 = std::clamp(int((y - dy) * stepY), 0, sh - 1);
    int sy1 = std::clamp(int(ceilf((y + 1 - dy) * stepY)), sy0 + 1, sh);
    for (int x = x0; x < x1; x++) {
      int sx0 = std::clamp(int((x - dx) * stepX), 0, sw - 1);
      int sx1 = std::clamp(int(ceilf((x + 1 - dx) * stepX)), sx0 + 1, sw);
      uint32_t weight = 0;
      for (int sy = sy0; sy < sy1; sy++) {
        for (int sx = sx0; sx < sx1; sx++) weight += alpha[sy * sw + sx];
      }
      if (weight * 256 / (15 * (sy1 - sy0) * (sx1 - sx0)) >= THIN_COVER) canvas.px[y * WIDTH + x] = SOLID_INK;
    }
  }
  free(alpha);
  return true;
}

// Turns everything drawn on plain paper inside a box into solid lettering: a
// pixel darkened by more than TITLE_DARKNESS/256 of the way to black becomes
// ink, the rest goes back to paper. For the title, which the pack holds as a
// picture. Its small first line is in a soft colour that is only about half
// as dark as ink at its darkest, so the bar is low.
constexpr int TITLE_DARKNESS = 40;
void solidify(Canvas &canvas, float dx, float dy, float dw, float dh, const uint8_t paper[3]) {
  int x0 = std::max(0, int(floorf(dx))), x1 = std::min(WIDTH, int(ceilf(dx + dw)));
  int y0 = std::max(0, int(floorf(dy))), y1 = std::min(HEIGHT, int(ceilf(dy + dh)));
  int paperLight = paper[0] * 3 + paper[1] * 6 + paper[2];
  uint16_t blank = uint16_t((paper[0] >> 3) << 11 | (paper[1] >> 2) << 5 | paper[2] >> 3);
  for (int y = y0; y < y1; y++) {
    for (int x = x0; x < x1; x++) {
      uint16_t &p = canvas.px[y * WIDTH + x];
      int light = ((p >> 11) << 3) * 3 + (((p >> 5) & 63) << 2) * 6 + ((p & 31) << 3);
      p = (paperLight - light) * 256 > paperLight * TITLE_DARKNESS ? SOLID_INK : blank;
    }
  }
}

// One line of text in the pack's footer font, centred on `centreX`, drawn at
// its native size so the small type stays crisp.
bool drawText(Canvas &canvas, const uint8_t *font, const char *text, float centreX, int top, const uint8_t ink[3]) {
  int glyphs = get<uint16_t>(font), stripW = get<uint16_t>(font + 2), stripH = get<uint16_t>(font + 4);
  const uint8_t *table = font + 8, *blob = table + glyphs * 8;
  auto find = [&](char c) -> const uint8_t * {
    for (int i = 0; i < glyphs; i++) {
      if (table[i * 8] == uint8_t(c)) return table + i * 8;
    }
    return nullptr;
  };
  int width = 0;
  for (const char *c = text; *c; c++) {
    if (const uint8_t *g = find(*c)) width += g[5];
  }
  uint8_t *strip = unpackAlpha(blob + 4, get<uint32_t>(blob), stripW, stripH);
  if (!strip) return false;
  int pen = int(centreX - width / 2.0f);
  for (const char *c = text; *c; c++) {
    const uint8_t *g = find(*c);
    if (!g) continue;
    int left = pen + int8_t(g[1]), glyphTop = top + int8_t(g[2]), stripX = get<uint16_t>(g + 6);
    for (int y = 0; y < g[4]; y++) {
      for (int x = 0; x < g[3]; x++) {
        int px = left + x, py = glyphTop + y;
        uint32_t cover = strip[y * stripW + stripX + x] * 256 / 15;
        if (!cover || px < 0 || py < 0 || px >= WIDTH || py >= HEIGHT) continue;
        if (cover >= SOLID_COVER) canvas.px[py * WIDTH + px] = SOLID_INK;
      }
    }
    pen += g[5];
  }
  free(strip);
  return true;
}

// Fills a shape with ink. Its corners are fractions of the box it stands in.
template <size_t N>
void fillShape(Canvas &canvas, const float (&corners)[N][2], float left, float top, float w, float h) {
  for (int y = std::max(0, int(top)); y < std::min(HEIGHT, int(ceilf(top + h))); y++) {
    for (int x = std::max(0, int(left)); x < std::min(WIDTH, int(ceilf(left + w))); x++) {
      bool inside = false;  // of the outline, by counting the sides to the right of this pixel's middle
      float px = (x + 0.5f - left) / w, py = (y + 0.5f - top) / h;
      for (size_t i = 0, j = N - 1; i < N; j = i++) {
        float ax = corners[i][0], ay = corners[i][1], bx = corners[j][0], by = corners[j][1];
        if ((ay > py) != (by > py) && px < (bx - ax) * (py - ay) / (by - ay) + ax) inside = !inside;
      }
      if (inside) canvas.px[y * WIDTH + x] = SOLID_INK;
    }
  }
}

// A glint: four thin points with hollow sides. It sits on whole pixels, an odd
// number across, or its points would come out uneven.
void drawGlint(Canvas &canvas, float left, float top, float size) {
  int across = int(size / 2) * 2 + 1;
  left = roundf(left + (size - across) / 2);
  top = roundf(top + (size - across) / 2);
  size = across;
  float corners[16][2];
  for (int i = 0; i < 16; i++) {
    float reach = i % 4 == 0 ? 0.5f : i % 4 == 2 ? 0.17f : 0.23f, turn = i * float(M_PI) / 8;
    corners[i][0] = 0.5f + reach * sinf(turn);
    corners[i][1] = 0.5f - reach * cosf(turn);
  }
  fillShape(canvas, corners, left, top, size, size);
}

// A battery: an outline filled from the left, with a bolt before it if
// charging. Sizes are panel pixels.
struct Meter {
  int w, h, line, nub, gap;
};
constexpr Meter CORNER_METER{26, 13, 2, 2, 2}, LARGE_METER{92, 42, 4, 6, 4};
constexpr int CORNER_INSET = 34;  // from the window's edges: the mat may sit a few millimetres off
constexpr int LARGE_METER_GAP = 14, BOLT_GAP = 12;

int boltWidth(const Meter &m) { return m.h * 5 / 8; }
int meterWidth(const Meter &m, bool charging) { return m.w + m.nub + (charging ? boltWidth(m) + BOLT_GAP : 0); }

void drawMeter(Canvas &canvas, const Meter &m, int left, int top, int level, bool charging) {
  auto fill = [&](int x0, int y0, int x1, int y1) {
    for (int y = std::max(y0, 0); y < std::min(y1, HEIGHT); y++) {
      for (int x = std::max(x0, 0); x < std::min(x1, WIDTH); x++) canvas.px[y * WIDTH + x] = SOLID_INK;
    }
  };
  if (charging) {
    // Corners as fractions of the bolt's box.
    constexpr float BOLT[][2] = {{0.64f, 0}, {0, 0.58f}, {0.43f, 0.58f}, {0.29f, 1}, {1, 0.38f}, {0.57f, 0.38f}};
    fillShape(canvas, BOLT, left, top, boltWidth(m), m.h);
    left += boltWidth(m) + BOLT_GAP;
  }
  int right = left + m.w, bottom = top + m.h, round = m.line / 2;  // the corners are left off, to round them
  fill(left + round, top, right - round, top + m.line);
  fill(left + round, bottom - m.line, right - round, bottom);
  fill(left, top + round, left + m.line, bottom - round);
  fill(right - m.line, top + round, right, bottom - round);
  fill(right, top + m.h * 3 / 10, right + m.nub, bottom - m.h * 3 / 10);
  int inset = m.line + m.gap, room = m.w - 2 * inset;
  int filled = level <= 0 ? 0 : std::max(m.line, room * std::min(level, 100) / 100);
  fill(left + inset, top + inset, left + inset + filled, bottom - inset);
}

// ---- panel -----------------------------------------------------------------

// The Inky library's inks (black, white, yellow, red, blue, green) and the
// controller's code for each, as in server/panel.py.
constexpr uint8_t SATURATED[6][3] = {{0, 0, 0}, {161, 164, 165}, {208, 190, 71}, {156, 72, 75}, {61, 59, 94}, {58, 91, 70}};
constexpr uint8_t DESATURATED[6][3] = {{0, 0, 0}, {255, 255, 255}, {255, 255, 0}, {255, 0, 0}, {0, 0, 255}, {0, 255, 0}};
constexpr uint8_t CODES[6] = {0, 1, 2, 3, 5, 6};

// Floyd-Steinberg dither of the canvas to the six inks.
void dither(const Canvas &canvas, float saturation, uint8_t *frame) {
  int inks[6][3];
  for (int i = 0; i < 6; i++) {
    for (int c = 0; c < 3; c++) inks[i][c] = int(SATURATED[i][c] * saturation + DESATURATED[i][c] * (1 - saturation));
  }
  std::vector<int16_t> errors(2 * (WIDTH + 2) * 3, 0);
  int16_t *here = errors.data() + 3, *below = here + (WIDTH + 2) * 3;
  for (int y = 0; y < HEIGHT; y++) {
    std::fill(below - 3, below + (WIDTH + 1) * 3, 0);
    for (int x = 0; x < WIDTH; x++) {
      uint16_t p = canvas.px[y * WIDTH + x];
      if (p == SOLID_INK) {
        // Lettering: black, whatever error its neighbours have pushed here, and
        // it passes none on. (CODES[0] is black, so there is nothing to OR in.)
        uint8_t &ink = frame[(y * WIDTH + x) / 2];
        ink = x & 1 ? uint8_t(ink & 0xF0) : uint8_t(0);
        continue;
      }
      int want[3] = {(p >> 11) * 255 / 31, ((p >> 5) & 63) * 255 / 63, (p & 31) * 255 / 31};
      int best = 0, bestDistance = INT32_MAX;
      for (int c = 0; c < 3; c++) want[c] = std::clamp(want[c] + here[x * 3 + c] / 16, 0, 255);
      for (int i = 0; i < 6; i++) {
        int d = 0;
        for (int c = 0; c < 3; c++) d += (want[c] - inks[i][c]) * (want[c] - inks[i][c]);
        if (d < bestDistance) {
          bestDistance = d;
          best = i;
        }
      }
      for (int c = 0; c < 3; c++) {
        int e = want[c] - inks[best][c];
        here[(x + 1) * 3 + c] += e * 7;
        below[(x - 1) * 3 + c] += e * 3;
        below[x * 3 + c] += e * 5;
        below[(x + 1) * 3 + c] += e;
      }
      uint8_t &out = frame[(y * WIDTH + x) / 2];
      out = x & 1 ? (out | CODES[best]) : uint8_t(CODES[best] << 4);
    }
    std::swap(here, below);
  }
}

}  // namespace

bool validPack(const uint8_t *data, size_t len) {
  return len > HEADER_BYTES + BLOB_TABLE_BYTES && memcmp(data, "AVPK", 4) == 0 &&
         get<uint16_t>(data + 4) == PACK_FORMAT;
}

const uint8_t *packId(const uint8_t *pack) { return pack + 36; }

bool drawable(const uint8_t *pack, const char *sci) { return findSprite(pack, sci, false) != nullptr; }

bool setupScreen(const uint8_t *pack, uint8_t *frame) {
  uint32_t bytes = get<uint32_t>(pack + HEADER_BYTES + 2 * 8 + 4);
  return stbi_zlib_decode_buffer(reinterpret_cast<char *>(frame), FRAME_BYTES,
                                 reinterpret_cast<const char *>(blob(pack, 2)), bytes) == int(FRAME_BYTES);
}

bool alignScreen(const uint8_t *pack, uint8_t *frame) {
  Canvas canvas{static_cast<uint16_t *>(malloc(size_t(WIDTH) * HEIGHT * 2))};
  if (!canvas.px) return false;
  const uint8_t white[3] = {255, 255, 255}, ink[3] = {0, 0, 0};
  canvas.fill(white);
  auto bar = [&](int x0, int y0, int x1, int y1) {
    for (int y = std::max(y0, 0); y < std::min(y1, HEIGHT); y++) {
      for (int x = std::max(x0, 0); x < std::min(x1, WIDTH); x++) canvas.px[y * WIDTH + x] = SOLID_INK;
    }
  };
  const uint8_t *font = blob(pack, 4);
  int lineH = get<uint16_t>(font + 6), midX = WIDTH / 2, midY = HEIGHT / 2;
  bool ok = true;
  char number[8];
  // A tick every unit, a longer one every five, a number every ten. Numbers
  // are left out where the two rulers cross.
  auto tick = [](int unit) { return unit % 10 == 0 ? 30 : unit % 5 == 0 ? 20 : 10; };
  bar(0, midY - 1, WIDTH, midY + 1);
  for (int unit = 0; unit * RULER_UNIT <= WIDTH; unit++) {
    int x = unit * RULER_UNIT;
    bar(x - 1, midY - tick(unit), x + 1, midY);
    if (unit % 10 || abs(x - midX) < 80 || x == 0 || x == WIDTH) continue;
    snprintf(number, sizeof number, "%d", unit);
    ok &= drawText(canvas, font, number, x, midY + 8, ink);
  }
  bar(midX - 1, 0, midX + 1, HEIGHT);
  for (int unit = 0; unit * RULER_UNIT <= HEIGHT; unit++) {
    int y = unit * RULER_UNIT;
    bar(midX, y - 1, midX + tick(unit), y + 1);
    if (unit % 10 || abs(y - midY) < 80 || y == 0 || y == HEIGHT) continue;
    snprintf(number, sizeof number, "%d", unit);
    ok &= drawText(canvas, font, number, midX + 62, y - lineH / 2, ink);
  }
  const char *lines[] = {"Each edge of the mat", "crosses a ruler. Type", "the four numbers into", "the setup page."};
  for (int i = 0; i < 4; i++) ok &= drawText(canvas, font, lines[i], midX + 275, midY + 130 + i * (lineH + 6), ink);
  if (ok) dither(canvas, 0, frame);
  free(canvas.px);
  return ok;
}

int render(const uint8_t *pack, const Bird *birds, int count, const Options &options, uint8_t *frame) {
  Header head(pack);
  std::vector<Tile> tiles;
  std::vector<uint32_t> counts;
  for (int i = 0; i < count; i++) {
    // A well-mixed roll per bird (splitmix32), so nearby seeds do not agree.
    uint32_t roll = options.seed + 0x9E3779B9u * (i + 1);
    roll = (roll ^ roll >> 16) * 0x85EBCA6Bu;
    roll = (roll ^ roll >> 13) * 0xC2B2AE35u;
    roll ^= roll >> 16;
    bool flight = (roll >> 16) < FLY_PROBABILITY * 65536;
    const uint8_t *sprite = flight ? findSprite(pack, birds[i].sci, true) : nullptr;
    if (!sprite) sprite = findSprite(pack, birds[i].sci, false);
    if (!sprite) continue;
    tiles.emplace_back(sprite);
    counts.push_back(birds[i].count);
    Tile &t = tiles.back();
    t.isNew = birds[i].isNew;
    for (int y = 0; y < t.sprite.maskH; y++) {
      for (int x = 0; x < t.sprite.maskW; x++) {
        int bit = y * t.sprite.maskW + x;
        if (t.sprite.mask[bit >> 3] >> (7 - (bit & 7)) & 1) {
          t.cells.push_back(x);
          t.cells.push_back(y);
        }
      }
    }
  }

  Canvas canvas{static_cast<uint16_t *>(malloc(size_t(WIDTH) * HEIGHT * 2))};
  if (!canvas.px) return -1;
  canvas.fill(head.paper);

  // Upstream display.py's mat_and_center: a 1:sqrt(2) opening centred on the
  // panel, a fixed-height title, a gap, and the collage in what is left.
  // However large the owner wants it, it keeps clear of the mat, which may sit
  // a few millimetres off.
  constexpr float CLEAR = 36;
  float windowW = options.window[1] - options.window[0], windowH = options.window[3] - options.window[2];
  float roomW = std::min(HEIGHT * options.opening / 1.41421f * options.collageWidth * options.size, windowW - 2 * CLEAR);
  float boxH = std::min(HEIGHT * options.opening * options.size, windowH - 2 * CLEAR), boxW = boxH / 1.41421f;
  char yearTitle[40] = "~year";
  if (!options.eyebrow) strcpy(yearTitle, "~year-headline");
  const uint8_t *forYear = options.year ? find(pack, yearTitle) : nullptr;  // an older pack has none
  ImageRecord title(forYear ? forYear : blob(pack, options.eyebrow ? 0 : 3));
  float titleH = options.title ? boxH * (options.eyebrow ? TITLE_HEIGHT : HEADLINE_HEIGHT) : 0;
  float titleW = options.title ? titleH * title.w / title.h : 0;
  if (titleW > boxW) {
    titleH *= boxW / titleW;
    titleW = boxW;
  }
  float gap = options.title ? roundf(boxH * TITLE_GAP) : 0;
  // The footer sits on the opening's bottom edge; everything else centres in what is left.
  const uint8_t *font = blob(pack, 4);
  bool footer = options.footer && *options.footer, large = options.battery >= 0 && options.charging;
  float footerH = footer ? get<uint16_t>(font + 6) + FOOTER_GAP : 0;
  if (large) footerH += LARGE_METER.h + LARGE_METER_GAP;
  float roomH = boxH - titleH - gap - footerH;

  Box bounds{0, 0, 1, 1};
  float scale = 1;
  bool ok = true;
  ImageRecord empty(blob(pack, 1));
  if (tiles.empty()) {
    bounds = {0, 0, float(empty.w) / head.dsf, float(empty.h) / head.dsf};
    scale = std::min(roomW * 0.6f / bounds.x1, roomH / bounds.y1);
  } else {
    bounds = layout(head, tiles, counts, options.names);
    scale = std::min(roomW / (bounds.x1 - bounds.x0), roomH / (bounds.y1 - bounds.y0));
  }
  float collageW = (bounds.x1 - bounds.x0) * scale, collageH = (bounds.y1 - bounds.y0) * scale;
  float top = (HEIGHT - footerH - (titleH + gap + collageH)) / 2 + options.shiftDown;
  float middle = WIDTH / 2.0f + options.shiftRight;
  float left = middle - collageW / 2, collageTop = top + titleH + gap;
  if (options.title) {
    ok &= drawImage(canvas, title, middle - titleW / 2, top, titleW, titleH);
    solidify(canvas, middle - titleW / 2, top, titleW, titleH, head.paper);
  }
  if (tiles.empty()) ok &= drawImage(canvas, empty, left, collageTop, collageW, collageH);

  auto place = [&](float x, float y) { return std::pair<float, float>{left + (x - bounds.x0) * scale, collageTop + (y - bounds.y0) * scale}; };
  int drawn = 0;
  for (Tile &t : tiles) {
    if (!t.placed) continue;
    auto [x, y] = place(t.x, t.y);
    ok &= drawImage(canvas, t.sprite.art, x, y, t.w * scale, t.h * scale);
    drawn++;
  }
  // Names go on last so a neighbour's artwork never covers them.
  for (Tile &t : tiles) {
    if (!t.placed || !t.label) continue;
    auto [x, y] = place(t.x + t.labelBox.x0, t.y + t.labelBox.y0);
    ok &= drawLabel(canvas, LabelRecord(t.label), x, y, (t.labelBox.x1 - t.labelBox.x0) * scale,
                    (t.labelBox.y1 - t.labelBox.y0) * scale, head.ink);
  }
  for (Tile &t : tiles) {
    if (!t.placed) continue;
    for (const Box &b : t.glints) {
      auto [x, y] = place(t.x + b.x0 + GLINT_MARGIN, t.y + b.y0 + GLINT_MARGIN);
      drawGlint(canvas, x, y, (b.x1 - b.x0 - 2 * GLINT_MARGIN) * scale);
    }
  }
  if (options.outline) {
    // A check on the alignment: with the readings right, this line shows as
    // an even border just inside all four edges of the mat.
    constexpr int INSET = 9, LINE = 2;
    int x0 = options.window[0] + INSET, x1 = options.window[1] - INSET;
    int y0 = options.window[2] + INSET, y1 = options.window[3] - INSET;
    for (int y = std::max(y0, 0); y < std::min(y1, HEIGHT); y++) {
      for (int x = std::max(x0, 0); x < std::min(x1, WIDTH); x++) {
        bool edge = x < x0 + LINE || x >= x1 - LINE || y < y0 + LINE || y >= y1 - LINE;
        if (edge) canvas.px[y * WIDTH + x] = SOLID_INK;
      }
    }
  }
  int footerTop = int((HEIGHT + boxH) / 2 + options.shiftDown - footerH + FOOTER_GAP);
  if (large) {
    drawMeter(canvas, LARGE_METER, lroundf(middle - meterWidth(LARGE_METER, true) / 2.0f), footerTop, options.battery, true);
    footerTop += LARGE_METER.h + LARGE_METER_GAP;
  } else if (options.battery >= 0) {
    drawMeter(canvas, CORNER_METER, options.window[1] - CORNER_INSET - meterWidth(CORNER_METER, false),
              options.window[3] - CORNER_INSET - CORNER_METER.h, options.battery, false);
  }
  if (footer) ok &= drawText(canvas, font, options.footer, middle, footerTop, head.ink);
  if (ok) dither(canvas, options.saturation, frame);
  free(canvas.px);
  return ok ? drawn : -1;
}

}  // namespace collage
