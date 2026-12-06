#!/usr/bin/env python3
"""Build the asset pack the standalone frame carries in flash.

Runs inside the render image (it needs upstream's frontend and Chromium):

  docker run --rm --shm-size 1g -v "$PWD/tools:/tools:ro" -v "$PWD/firmware:/out" \\
      avian-birdframe python /tools/build_pack.py /out/assets.bin

The pack holds, for every bird and pose: the artwork (JPEG plus a 4-bit alpha
mask), upstream's packing silhouette, and the name label as upstream's frontend
drew it at three tile sizes. It also holds the title (with and without its
small first line), the empty-nest card, the setup screen, and letter shapes
for the footer line. Format: see firmware/lib/collage/pack.h.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import io
import json
import os
import struct
import zlib
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, "/app")
import capture  # noqa: E402
import panel  # noqa: E402  (server/panel.py: the panel's inks and packing)

PAPER = (236, 234, 223)
# Renamed since upstream's label file was written.
EXTRA_NAMES = {
    "gymnogyps-californianus": ("Gymnogyps californianus", "California Condor"),
    "leiothlypis-lucidae": ("Leiothlypis luciae", "Lucy's Warbler"),
    "oreothlypis-ruficapilla": ("Oreothlypis ruficapilla", "Nashville Warbler"),
    "urile-penicillatus": ("Urile penicillatus", "Brandt's Cormorant"),
}
# Birds per captured page. Fewer birds means larger tiles, and upstream sizes
# and places a label differently on a large tile than on a small one.
PAGE_SIZES = (3, 9, 24)
CELL = 4  # css px per label collision cell: upstream's GRID_STRIDE
ART_BITS = 2    # alpha depth kept for artwork edges
LABEL_BITS = 1  # and for lettering, which is captured at 3x and scaled down
FOOTER_PX = 30  # size of the footer line's type, in panel pixels


def coverage(alpha: Image.Image, bits: int) -> bytes:
    """An alpha channel at `bits` per pixel (1, 2 or 4), rows packed from the
    most significant bit and padded to a byte, then zlib-compressed. The first
    byte is `bits`."""
    levels = (1 << bits) - 1
    values = alpha.point(lambda a: round(a / 255 * levels)).tobytes()
    per_byte = 8 // bits
    rows = bytearray()
    for y in range(alpha.height):
        row = values[y * alpha.width:(y + 1) * alpha.width]
        row += bytes(-len(row) % per_byte)
        for i in range(0, len(row), per_byte):
            byte = 0
            for v in row[i:i + per_byte]:
                byte = byte << bits | v
            rows.append(byte)
    return bytes([bits]) + zlib.compress(bytes(rows), 9)


def image_record(rgba: Image.Image, quality: int, longest: int | None = None) -> bytes:
    """u16 w, h; u32 jpeg bytes, alpha bytes; then both blobs."""
    if longest and max(rgba.size) > longest:
        scale = longest / max(rgba.size)
        rgba = rgba.resize((round(rgba.width * scale), round(rgba.height * scale)), Image.LANCZOS)
    flat = Image.new("RGB", rgba.size, PAPER)
    flat.paste(rgba.convert("RGB"), mask=rgba.getchannel("A"))
    buf = io.BytesIO()
    flat.save(buf, "JPEG", quality=quality, subsampling=2 if quality < 80 else 0)
    alpha = coverage(rgba.getchannel("A"), ART_BITS)
    return struct.pack("<HHII", rgba.width, rgba.height, buf.tell(), len(alpha)) + buf.getvalue() + alpha


def label_record(tile, shot):
    """One captured label: where it sits relative to its bird, its ink, and
    the boxes the packer must keep clear."""
    ix, iy, iw, ih = tile["img"]
    lx, ly, lw, lh = tile["label"]
    d = capture.DSF
    box = (int(lx * d) - 2, int(ly * d) - 2, int((lx + lw) * d + 0.999) + 2, int((ly + lh) * d + 0.999) + 2)
    ink = shot.crop(box).getchannel("A")
    bbox = ink.getbbox()
    if not bbox:
        return None
    ink = ink.crop(bbox)
    # Label origin and size in css px, relative to the bird's top-left.
    dx, dy = (box[0] + bbox[0]) / d - ix, (box[1] + bbox[1]) / d - iy
    w, h = ink.width / d, ink.height / d
    step = CELL * d
    cells = []
    for cy in range(0, ink.height, step):
        run = None
        for cx in range(0, ink.width + step, step):
            on = cx < ink.width and ink.crop((cx, cy, cx + step, cy + step)).getbbox() is not None
            if on and run is None:
                run = cx
            if not on and run is not None:
                cells.append((dx + run / d, dy + cy / d, dx + min(cx, ink.width) / d, dy + min(cy + step, ink.height) / d))
                run = None
    alpha = coverage(ink, LABEL_BITS)
    head = struct.pack("<6fHHIH", iw, ih, dx, dy, w, h, ink.width, ink.height, len(alpha), len(cells))
    # Cell boxes in quarter css px.
    return head + b"".join(struct.pack("<4h", *(round(v * 4) for v in c)) for c in cells) + alpha


def footer_font() -> bytes:
    """Letter shapes for the one line the frame writes itself (the date, or a
    note that it is offline): printable ASCII in a small serif italic.

    u16 glyphs, stripW, stripH, lineHeight; glyphs x (u8 char, i8 xOffset,
    yOffset, u8 w, h, advance, u16 stripX); u32 alphaBytes; alpha of a strip
    holding every glyph side by side."""
    font = ImageFont.truetype("/usr/share/fonts/truetype/liberation/LiberationSerif-Italic.ttf", FOOTER_PX)
    ascent, descent = font.getmetrics()
    pad = FOOTER_PX
    glyphs, images = [], []
    x = 0
    for code in range(32, 127):
        cell = Image.new("L", (pad * 3, ascent + descent + pad), 0)
        ImageDraw.Draw(cell).text((pad, 0), chr(code), font=font, fill=255)
        box = cell.getbbox() or (pad, 0, pad, 0)
        ink = cell.crop(box)
        glyphs.append(struct.pack("<BbbBBBH", code, box[0] - pad, box[1], ink.width, ink.height,
                                  round(font.getlength(chr(code))), x))
        images.append((x, ink))
        x += ink.width
    strip = Image.new("L", (max(x, 1), max(i.height for _, i in images)), 0)
    for at, ink in images:
        strip.paste(ink, (at, 0))
    alpha = coverage(strip, 2)
    return (struct.pack("<HHHH", len(glyphs), strip.width, strip.height, ascent + descent) + b"".join(glyphs)
            + struct.pack("<I", len(alpha)) + alpha)


def setup_screen() -> bytes:
    """Full-panel instructions shown while the frame waits to be set up:
    the panel's own pixels, zlib-compressed.

    The lettering is solid black ink on dithered paper. Blended into the
    paper and dithered with it, thin strokes and small type come out on the
    glass as a scatter of dots (the collage's lettering is solid for the same
    reason: see SOLID_INK in collage.cpp)."""
    paper = Image.new("RGB", (panel.WIDTH, panel.HEIGHT), PAPER)
    ink = Image.new("1", (panel.WIDTH, panel.HEIGHT), 0)
    draw = ImageDraw.Draw(ink)
    draw.fontmode = "1"   # no soft edges: a pixel is ink or it is not
    hand = os.path.join(capture.FRONTEND, "fonts", "Caveat.ttf")
    serif = next((p for p in ("/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf",
                              "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf") if os.path.exists(p)), hand)
    bold = next((p for p in ("/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf",) if os.path.exists(p)), serif)

    def line(text, y, font, size):
        f = ImageFont.truetype(font, size)
        draw.text(((panel.WIDTH - draw.textlength(text, font=f)) / 2, y), text, font=f, fill=1)

    line("Avian Visitors", 420, bold, 54)
    line("Let's find your birds", 500, hand, 130)
    line("1.  On a phone, join the Wi-Fi network", 760, serif, 46)
    line("Avian Frame", 830, hand, 96)
    line("2.  A setup page opens. If it doesn't, visit", 990, serif, 46)
    line("http://192.168.4.1", 1060, hand, 96)
    line("3.  Choose your Wi-Fi and enter your postal code", 1220, serif, 46)
    line("To return here later, hold the button on the back for three seconds.", 1420, serif, 38)

    packed = panel.pack(paper, 0.6)
    codes = bytearray(panel.WIDTH * panel.HEIGHT)
    codes[0::2] = bytes(b >> 4 for b in packed)
    codes[1::2] = bytes(b & 0x0F for b in packed)
    black = panel.CODES[0]
    for at, lit in enumerate(ink.tobytes("raw", "L")):
        if lit:
            codes[at] = black
    return zlib.compress(bytes(left << 4 | right for left, right in zip(codes[0::2], codes[1::2])), 9)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--art-px", type=int, default=320, help="longest side of stored artwork")
    ap.add_argument("--quality", type=int, default=58, help="JPEG quality of stored artwork")
    ap.add_argument("--title", default="Avian Visitors")
    ap.add_argument("--subtitle", default="Heard Today")
    ap.add_argument("--no-flight", action="store_true", help="leave out flight poses (halves the pack)")
    ap.add_argument("--only", help="comma-separated slugs, for a quick test pack")
    args = ap.parse_args()

    dims = json.load(open(os.path.join(capture.FRONTEND, "dims.json")))
    masks = json.load(open(os.path.join(capture.FRONTEND, "masks.json")))
    english = json.load(open(os.path.join(capture.UPSTREAM, "model", "l18n", "labels_en.json")))
    named = {capture.slugify(sci): (sci, com) for sci, com in english.items()}
    named.update(EXTRA_NAMES)
    bases = sorted(k for k in dims if not k.endswith("-2") and k in masks)
    if args.only:
        bases = [b for b in bases if b in args.only.split(",")]
    missing = [b for b in bases if b not in named]
    if missing:
        raise SystemExit("no English name for: " + ", ".join(missing))
    species = [{"sci": named[b][0], "com": named[b][1], "n": 100, "slug": b} for b in bases]

    cap = capture.Capturer()
    labels = {}  # slug -> [label record per page size]
    collage_size = None
    for flight in (False,) if args.no_flight else (False, True):
        for size in PAGE_SIZES:
            for at in range(0, len(species), size):
                batch = species[at:at + size]
                if len(batch) < size and at:  # pad the tail so its tiles match the size class
                    batch = species[-size:]
                layout, shot = cap.page([{k: s[k] for k in ("sci", "com", "n")} for s in batch], flight=flight)
                collage_size = layout["client"]
                by_sci = {s["sci"]: s["slug"] for s in batch}
                for tile in layout["tiles"]:
                    slug = by_sci[tile["sci"]] + ("-2" if flight else "")
                    if tile["label"] is None or tile["img"][2] < 1:
                        continue
                    rec = label_record(tile, shot)
                    have = labels.setdefault(slug, {})
                    if rec and size not in have:
                        have[size] = rec
            print(f"captured labels: {'flight' if flight else 'perched'}, {size} per page", flush=True)

    layout, shot = cap.page([species[0]], title=args.title, subtitle=args.subtitle)
    d = capture.DSF
    x, y, w, h = layout["head"][0]
    head = shot.crop((int(x * d), int(y * d), int((x + w) * d), int((y + h) * d)))
    title = image_record(head.crop(head.getchannel("A").getbbox()), 92)
    # The headline alone, for owners who turn the small first line off.
    layout, shot = cap.page([species[0]], title="", subtitle=args.subtitle)
    x, y, w, h = layout["head"][0]
    head = shot.crop((int(x * d), int(y * d), int((x + w) * d), int((y + h) * d)))
    headline = image_record(head.crop(head.getchannel("A").getbbox()), 92)

    # The empty card is the nest illustration over one line of text; the nest
    # is art, so it has to be visible for this one capture.
    saved = capture.shoot.HIDE_CSS
    capture.shoot.HIDE_CSS = saved.replace("#collage img { visibility: hidden !important; }", "")
    try:
        layout, shot = cap.page([])
    finally:
        capture.shoot.HIDE_CSS = saved
    x, y, w, h = layout["empty"][0]
    card = shot.crop((int(x * d), int(y * d), int((x + w) * d), int((y + h) * d)))
    empty = image_record(card.crop(card.getchannel("A").getbbox()), 75, longest=640)
    cap.close()

    sprites = []
    for base in bases:
        for slug in (base,) if args.no_flight else (base, base + "-2"):
            art = Image.open(os.path.join(capture.ART, slug + ".png")).convert("RGBA")
            scale = args.art_px / max(art.size)
            art = art.resize((max(1, round(art.width * scale)), max(1, round(art.height * scale))), Image.LANCZOS)
            mask = masks[slug]
            bits = base64.b64decode(mask["bits"])
            recs = [labels.get(slug, {}).get(size) for size in PAGE_SIZES]
            recs = [r for r in recs if r]
            body = struct.pack("<HHHHHB", dims[slug][0], dims[slug][1], mask["w"], mask["h"], len(bits), len(recs))
            body += bits + b"".join(struct.pack("<I", len(r)) + r for r in recs) + image_record(art, args.quality)
            sprites.append((slug.encode(), body))
    unlabelled = [s.decode() for s, _ in sprites if s.decode() not in labels]
    if unlabelled:
        print("no label captured for:", ", ".join(unlabelled))

    screen = setup_screen()
    look = capture.LOOK
    blobs = (title, empty, screen, headline, footer_font())
    # The pack's identity, for the frame to tell an update from what it has.
    pack_id = hashlib.md5(b"".join(blobs) + b"".join(slug + body for slug, body in sprites)).digest()
    header = struct.pack("<4sHHHH4fBB3B3B16s", b"AVPK", 1, len(sprites), collage_size[0], collage_size[1],
                         look["xbias"], look["ybias"], look["count_exp"], look["small_floor"],
                         look["pad"], capture.DSF, *PAPER, 0, 0, 0, pack_id)
    index_size = len(sprites) * 44
    fixed = len(header) + 8 * len(blobs) + index_size
    parts, offset = [], fixed
    table = b""
    for blob in blobs:
        table += struct.pack("<II", offset, len(blob))
        parts.append(blob)
        offset += len(blob)
    index = b""
    for slug, body in sprites:
        index += struct.pack("<40sI", slug, offset)
        parts.append(body)
        offset += len(body)
    with open(args.out, "wb") as f:
        f.write(header + table + index + b"".join(parts))
    print(f"{args.out}: id {pack_id.hex()}, {len(sprites)} sprites, {offset / 1e6:.2f} MB "
          f"(title {len(title) // 1024} KB, empty {len(empty) // 1024} KB, setup {len(screen) // 1024} KB)")


if __name__ == "__main__":
    main()
