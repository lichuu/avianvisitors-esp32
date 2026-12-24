// The release this firmware was built as: the release workflow sets
// FRAME_VERSION from the tag. A build made by hand is "dev".
#pragma once

#ifndef FRAME_VERSION
#define FRAME_VERSION dev
#endif
#define FRAME_VERSION_TEXT_(v) #v
#define FRAME_VERSION_TEXT(v) FRAME_VERSION_TEXT_(v)

constexpr char VERSION[] = FRAME_VERSION_TEXT(FRAME_VERSION);
