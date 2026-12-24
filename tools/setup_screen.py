#!/usr/bin/env python3
"""The setup screen a pack holds. tools/build_pack.py puts it in a new pack;
run on packs already built, this changes theirs, so that new wording does not
take an hour of drawing birds again. Runs in the render image:

  docker run --rm -v "$PWD/tools:/tools:ro" -v "$PWD/packs:/out" \\
      avian-birdframe python /tools/setup_screen.py /out/*.bin
"""
from __future__ import annotations

import hashlib
import os
import struct
import sys
import zlib

from PIL import Image, ImageDraw, ImageFont

sys.path[:0] = ["/app", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "server")]
import panel  # noqa: E402  (server/panel.py: the panel's inks and packing)

FRONTEND = os.path.join(os.environ.get("AVIAN_DIR", "/opt/AvianVisitors"), "avian", "frontend")
PAPER = (236, 234, 223)
# Where the setup screen's text may go, in panel pixels: the mat's window
# (behindMat in collage.h), less 8 mm all round.
SETUP_ROOM = (221, 259, 959, 1363)
# How a pack starts (firmware/lib/collage/pack.h): the header, whose last 16
# bytes are the pack's id, the blobs' (offset, length), then the sprites' index.
HEADER, BLOBS, SCREEN, ENTRY = 52, 5, 2, 44


def setup_screen() -> bytes:
    """Full-panel instructions shown while the frame waits to be set up:
    the panel's own pixels, zlib-compressed.

    They keep to the part of the panel that shows through the mat, with room
    to spare: a mat never sits quite where it should.

    The lettering is solid black ink on dithered paper. Blended into the
    paper and dithered with it, thin strokes and small type come out on the
    glass as a scatter of dots (the collage's lettering is solid for the same
    reason: see SOLID_INK in collage.cpp)."""
    paper = Image.new("RGB", (panel.WIDTH, panel.HEIGHT), PAPER)
    ink = Image.new("1", (panel.WIDTH, panel.HEIGHT), 0)
    draw = ImageDraw.Draw(ink)
    draw.fontmode = "1"   # no soft edges: a pixel is ink or it is not
    hand = os.path.join(FRONTEND, "fonts", "Caveat.ttf")
    serif = next((p for p in ("/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf",
                              "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf") if os.path.exists(p)), hand)
    bold = next((p for p in ("/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf",) if os.path.exists(p)), serif)

    left, top, right, bottom = SETUP_ROOM

    def line(text, y, font, size):
        f = ImageFont.truetype(font, size)
        draw.text(((left + right - draw.textlength(text, font=f)) / 2, y), text, font=f, fill=1)

    line("Avian Visitors", 284, bold, 46)
    line("Let's find your birds", 346, hand, 106)
    line("1.  On a phone, join this Wi-Fi:", 538, serif, 42)
    line("Avian Frame", 592, hand, 100)
    line("2.  If no page opens, go to:", 766, serif, 42)
    line("http://192.168.4.1", 820, hand, 100)
    line("3.  Choose your Wi-Fi and enter", 994, serif, 42)
    line("your postal code.", 1046, serif, 42)
    line("To come back here later, hold the button", 1226, serif, 38)
    line("on the back for three seconds.", 1272, serif, 38)
    x0, y0, x1, y1 = ink.getbbox()
    if x0 < left or y0 < top or x1 > right or y1 > bottom:
        raise SystemExit(f"the setup screen's text, {ink.getbbox()}, would run under the mat: keep it within {SETUP_ROOM}")

    packed = panel.pack(paper, 0.6)
    codes = bytearray(panel.WIDTH * panel.HEIGHT)
    codes[0::2] = bytes(b >> 4 for b in packed)
    codes[1::2] = bytes(b & 0x0F for b in packed)
    black = panel.CODES[0]
    for at, lit in enumerate(ink.tobytes("raw", "L")):
        if lit:
            codes[at] = black
    return zlib.compress(bytes(left << 4 | right for left, right in zip(codes[0::2], codes[1::2])), 9)


def swap(pack: bytes, screen: bytes) -> bytes:
    """The same pack with `screen` for its setup screen, just as build_pack.py
    would have written it."""
    blobs = [struct.unpack_from("<II", pack, HEADER + 8 * i) for i in range(BLOBS)]
    index = HEADER + 8 * BLOBS
    count = struct.unpack_from("<H", pack, 6)[0]
    names = [pack[index + ENTRY * i:index + ENTRY * i + 40] for i in range(count)]
    starts = [struct.unpack_from("<I", pack, index + ENTRY * i + 40)[0] for i in range(count)]
    at, length = blobs[SCREEN]
    grown = len(screen) - length
    out = bytearray(pack[:at] + screen + pack[at + length:])

    def moved(offset):
        return offset + grown if offset > at else offset

    for i, (offset, size) in enumerate(blobs):
        struct.pack_into("<II", out, HEADER + 8 * i, moved(offset), len(screen) if i == SCREEN else size)
    for i, offset in enumerate(starts):
        struct.pack_into("<I", out, index + ENTRY * i + 40, moved(offset))
    digest = hashlib.md5()
    first = index + ENTRY * count
    ends = [moved(offset) for offset in starts[1:]] + [len(out)]
    digest.update(out[first:moved(starts[0])])
    for name, offset, end in zip(names, starts, ends):
        digest.update(name.rstrip(b"\0") + out[moved(offset):end])
    out[HEADER - 16:HEADER] = digest.digest()
    return bytes(out)


def main():
    screen = setup_screen()
    for path in sys.argv[1:]:
        with open(path, "rb") as f:
            pack = swap(f.read(), screen)
        with open(path, "wb") as f:
            f.write(pack)
        print(f"{path}: id {pack[HEADER - 16:HEADER].hex()}")


if __name__ == "__main__":
    main()
