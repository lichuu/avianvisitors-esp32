// Tests the list of birds a frame has heard, on a PC.
//   g++ -O2 -std=c++17 -Wall -Ifirmware/lib/firsts tools/firsts_test.cpp -o firsts_test && ./firsts_test
#include <cstdio>
#include <string>

#include "firsts.h"

namespace {

struct Bird {
  std::string sci;
  uint32_t count;
  bool isNew = false;
};

int failures = 0;

void check(bool ok, const char *what) {
  if (ok) return;
  printf("FAILED: %s\n", what);
  failures++;
}

std::string drawn(std::vector<Bird> birds, size_t room) {
  firsts::choose(birds, room);
  std::string all;
  for (const Bird &b : birds) all += b.sci + (b.isNew ? "* " : " ");
  return all;
}

}  // namespace

int main() {
  using firsts::hashOf;
  const uint32_t jay = hashOf("Cyanocitta cristata"), swan = hashOf("Cygnus columbianus"), owl = hashOf("Bubo virginianus");
  firsts::Book book;
  book.learn(jay, 900);
  book.learn(owl, 2);
  check(book.knows(jay), "a bird in the records is known");
  check(!book.knows(owl), "one or two calls in the records are not enough");
  book.changed = false;
  check(!book.meet(jay, 50, 100), "a known bird is not new");
  check(!book.meet(swan, 2, 100), "two calls are not enough to be new");
  check(!book.changed, "nothing learned, nothing to save");
  check(book.meet(swan, 3, 100), "three calls are");
  check(book.changed, "a new bird is worth saving");
  check(book.meet(swan, 1, 106), "it stays new for the week, however little it calls");
  check(!book.meet(swan, 40, 107), "and then is not");
  book.tidy(107);
  check(book.fresh.empty(), "the week over, its date is dropped");
  check(!book.meet(swan, 40, 400), "it is never new again");

  firsts::Book full;
  for (uint32_t i = 0; i < 2000; i++) full.learn(i * 2654435761u, 9);
  check(full.known.size() == firsts::MOST_KNOWN, "the list stops at its limit");
  check(!full.meet(swan, 50, 1), "with the list full nothing is new");
  firsts::Book flood;
  for (uint32_t i = 1; i <= 100; i++) flood.meet(i * 2654435761u, 9, 1);
  check(flood.fresh.size() == firsts::MOST_FRESH, "a flood of new birds is cut short");

  check(drawn({{"a", 9}, {"b", 8}}, 3) == "a b ", "a short list is left alone");
  check(drawn({{"a", 9}, {"b", 8}, {"c", 7}, {"d", 6}}, 3) == "a b c ", "with nothing new the most heard are drawn");
  check(drawn({{"a", 9}, {"b", 8}, {"c", 7}, {"d", 6}, {"e", 3, true}}, 3) == "a b e* ", "a new bird takes the last place");
  check(drawn({{"a", 9}, {"b", 8, true}, {"c", 7, true}, {"d", 6, true}}, 3) == "a b* c* ", "new birds already drawn use up the places");
  check(drawn({{"a", 9}, {"b", 8}, {"c", 7, true}, {"d", 6}, {"e", 3, true}}, 3) == "a c* e* ", "a new bird never pushes out another");
  check(drawn({{"a", 9}, {"b", 8}, {"c", 7}, {"d", 6, true}, {"e", 5, true}, {"f", 4, true}}, 3) == "a d* e* ", "two at most");
  printf(failures ? "%d failed\n" : "firsts: all passed\n", failures);
  return failures != 0;
}
