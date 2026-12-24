// Which birds a frame has never heard before, and making sure they are seen.
//
// The frame keeps a list of every species heard where it listens. It starts
// from BirdWeather's records, so on its first day the usual birds are not all
// news. A bird that is not on the list is new: it joins the list, sparkles on
// the picture for a week, and gets a place there even if it called only a little.
//
// Portable C++ with no Arduino dependencies: tools/firsts_test.cpp runs it on a PC.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace firsts {

constexpr uint32_t NEW_DAYS = 7;   // as long as the picture looks back
constexpr uint32_t ENOUGH = 3;     // calls it takes: one or two are often a mistaken identity
constexpr size_t PLACES = 2;       // places on the picture kept for new birds
constexpr size_t MOST_KNOWN = 700, MOST_FRESH = 16;  // what there is room to store

// FNV-1a. A species is stored as this, four bytes in place of a name.
inline uint32_t hashOf(const char *sci) {
  uint32_t hash = 0x811C9DC5;
  for (; *sci; sci++) hash = (hash ^ uint8_t(*sci)) * 0x01000193;
  return hash;
}

struct Fresh {
  uint32_t bird, day;  // which, and the day (since 1970) it was first heard
};

struct Book {
  std::vector<uint32_t> known;  // every bird heard, new ones too
  std::vector<Fresh> fresh;     // the new ones
  bool changed = false;         // since it was loaded: worth saving

  bool knows(uint32_t bird) const { return std::find(known.begin(), known.end(), bird) != known.end(); }

  // A bird from the records, so not news.
  void learn(uint32_t bird, uint32_t calls) {
    if (calls < ENOUGH || knows(bird) || known.size() >= MOST_KNOWN) return;
    known.push_back(bird);
    changed = true;
  }

  // A bird heard lately. True if it is new.
  bool meet(uint32_t bird, uint32_t calls, uint32_t today) {
    for (const Fresh &f : fresh) {
      if (f.bird == bird) return today - f.day < NEW_DAYS;
    }
    // With the list full there is no telling, so nothing more is new.
    if (calls < ENOUGH || knows(bird) || known.size() >= MOST_KNOWN) return false;
    known.push_back(bird);
    changed = true;
    if (fresh.size() >= MOST_FRESH) return false;
    fresh.push_back({bird, today});
    return true;
  }

  // Forgets when the older ones were new.
  void tidy(uint32_t today) {
    size_t before = fresh.size();
    fresh.erase(std::remove_if(fresh.begin(), fresh.end(), [&](const Fresh &f) { return today - f.day >= NEW_DAYS; }),
                fresh.end());
    changed |= fresh.size() != before;
  }
};

// Cuts `birds`, most heard first, to the `room` that will be drawn. A new bird
// is seldom among the most heard, so new ones past the cut take the places of
// the least heard before it, up to PLACES in all. `Bird` has a bool isNew.
template <typename Bird>
void choose(std::vector<Bird> &birds, size_t room) {
  if (birds.size() <= room) return;
  std::vector<Bird> late;
  size_t already = std::count_if(birds.begin(), birds.begin() + room, [](const Bird &b) { return b.isNew; });
  for (size_t i = room; i < birds.size() && already + late.size() < PLACES; i++) {
    if (birds[i].isNew) late.push_back(birds[i]);
  }
  birds.erase(birds.begin() + room, birds.end());
  for (size_t i = birds.size(); i-- > 0 && birds.size() + late.size() > room;) {
    if (!birds[i].isNew) birds.erase(birds.begin() + i);
  }
  birds.insert(birds.end(), late.begin(), late.end());
}

}  // namespace firsts
