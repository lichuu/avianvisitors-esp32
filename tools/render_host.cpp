// Runs the board's collage renderer on a PC.
//   g++ -O2 -std=c++17 -Ifirmware/lib/collage tools/render_host.cpp firmware/lib/collage/collage.cpp -o render_host
//   ./render_host assets.bin frame.bin [--no-names] [--no-eyebrow] [--mat] [--window=l,r,t,b] [--rulers] [--outline] [--size=100] [--setup] [--year] "Cyanocitta cristata=40" "Poecile atricapillus=25*" ...
// A * after a count marks a new bird, which gets a star.
// frame.bin is what the panel would be sent; server/panel.py's unpack() turns it into a PNG.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "collage.h"

int main(int argc, char **argv) {
  if (argc < 3) return fprintf(stderr, "usage: %s pack frame.bin [--no-names] [--setup] 'Sci name=count'...\n", argv[0]), 2;
  FILE *f = fopen(argv[1], "rb");
  if (!f) return perror(argv[1]), 1;
  fseek(f, 0, SEEK_END);
  std::vector<uint8_t> pack(ftell(f));
  rewind(f);
  if (fread(pack.data(), 1, pack.size(), f) != pack.size()) return perror("read"), 1;
  fclose(f);
  if (!collage::validPack(pack.data(), pack.size())) return fprintf(stderr, "not an asset pack\n"), 1;

  collage::Options options;
  std::vector<std::string> names;
  std::vector<collage::Bird> birds;
  bool setup = false, rulers = false;
  for (int i = 3; i < argc; i++) {
    if (!strcmp(argv[i], "--no-names")) options.names = false;
    else if (!strcmp(argv[i], "--no-eyebrow")) options.eyebrow = false;
    else if (!strcmp(argv[i], "--mat")) options.behindMat();
    else if (!strcmp(argv[i], "--setup")) setup = true;
    else if (!strcmp(argv[i], "--rulers")) rulers = true;
    else if (!strcmp(argv[i], "--outline")) options.outline = true;
    else if (!strncmp(argv[i], "--window=", 9)) {  // the mat window's edges, in ruler units
      float at[4] = {0, 0, 0, 0};
      sscanf(argv[i] + 9, "%f,%f,%f,%f", &at[0], &at[1], &at[2], &at[3]);
      options.behindMat(at[0] * 10, at[1] * 10, at[2] * 10, at[3] * 10);
    }
    else if (!strncmp(argv[i], "--size=", 7)) options.size = atoi(argv[i] + 7) / 100.0f;
    else if (!strncmp(argv[i], "--seed=", 7)) options.seed = atoi(argv[i] + 7);
    else if (!strncmp(argv[i], "--footer=", 9)) options.footer = argv[i] + 9;
    else if (!strncmp(argv[i], "--battery=", 10)) options.battery = atoi(argv[i] + 10);
    else if (!strcmp(argv[i], "--charging")) options.charging = true;
    else if (!strcmp(argv[i], "--year")) options.year = true;
    else names.push_back(argv[i]);
  }
  for (std::string &n : names) {
    size_t eq = n.find('=');
    uint32_t count = eq == std::string::npos ? 1 : atoi(n.c_str() + eq + 1);
    if (eq != std::string::npos) n[eq] = 0;
    if (!collage::drawable(pack.data(), n.c_str())) fprintf(stderr, "no artwork: %s\n", n.c_str());
    birds.push_back({n.c_str(), count, eq != std::string::npos && n.back() == '*'});
  }
  std::vector<uint8_t> frame(collage::FRAME_BYTES);
  int drawn = 0;
  if (rulers) drawn = collage::alignScreen(pack.data(), frame.data()) ? 0 : -1;
  else if (setup) drawn = collage::setupScreen(pack.data(), frame.data()) ? 0 : -1;
  else drawn = collage::render(pack.data(), birds.data(), birds.size(), options, frame.data());
  if (drawn < 0) return fprintf(stderr, "render failed\n"), 1;
  f = fopen(argv[2], "wb");
  fwrite(frame.data(), 1, frame.size(), f);
  fclose(f);
  printf("drew %d birds\n", drawn);
}
