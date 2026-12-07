// The illustration sets the update feed offers besides the built-in art, for
// the setup page's Artwork list. The release workflow rewrites this file with
// tools/publish.py sets before it builds the firmware; as committed, the list
// is empty and the setup page shows no choice.
#pragma once

struct ArtSet {
  const char *key, *name;
};

// Ends with a null key.
constexpr ArtSet ART_SETS[] = {
    {nullptr, nullptr},
};
