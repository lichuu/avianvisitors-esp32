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

--bundle ID (repeat it for several regions of one style) draws a bundle from
avianvisitors.com/bundles: upstream's installer downloads and verifies it, and
its birds replace or join the built-in ones. A bird the bundle lacks keeps the
built-in art, because most bundles are a region's additions to the built-in
set and hold none of its birds.

--more FILE fills the room left beside those birds: it takes the birds FILE
names from upstream's set for the whole United States, which is too large to
carry whole. tools/more_birds.txt has the ones heard most that the built-in set
lacks.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import io
import json
import os
import struct
import tempfile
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
# Where a name bends tightly its letters or its words can run together. Past
# this much (see capture.py) it reads badly, and the bird is captured again on
# pages of these sizes: a slightly different tile often takes its name along
# another edge.
CROWDED = 1
OTHER_SIZES = {3: (4, 2, 5), 9: (8, 11, 7), 24: (21, 28, 18)}
MORE_BIRDS_FROM = "official-japanese-woodblock-us"
CELL = 4  # css px per label collision cell: upstream's GRID_STRIDE
ART_BITS = 2    # alpha depth kept for artwork edges
LABEL_BITS = 1  # and for lettering, which is captured at 3x and scaled down
FOOTER_PX = 30  # size of the footer line's type, in panel pixels
PARTITION = 0xAF0000  # the assets partition in firmware/partitions_standalone.csv
# Where the setup screen's text may go, in panel pixels: the mat's window
# (behindMat in collage.h), less 8 mm all round.
SETUP_ROOM = (221, 259, 959, 1363)


def install_bundles(ids, root, only=None):
    """Install bundles into `root` with upstream's installer, which checks every
    file against the catalog's hashes; `only` is a list of scientific names to
    fetch, for part of a large one. Returns their size and silhouette tables
    (keyed as the frontend's: slug, slug-2), slug -> PNG path, slug ->
    (scientific, common) name, and a credit line."""
    import bundle_runtime  # upstream; capture put its directory on the path
    try:
        if only:
            # Upstream trims a bundle to the birds of a place, which it works
            # out here. These birds are chosen already.
            chosen = {"schema_version": 1, "species": sorted(set(only))}
            chosen["basis_sha256"] = hashlib.sha256(json.dumps(chosen["species"]).encode()).hexdigest()
            bundle_runtime._resolve_selection_basis = lambda config: chosen
        bundle_runtime.use_many(list(ids), root=root, config={}, all_species=not only)
        bundle = bundle_runtime.active_bundle(root)
    except bundle_runtime.BundleError as error:
        raise SystemExit(f"bundle: {error}")
    dims = json.load(open(bundle.dims_path))
    masks = json.load(open(bundle.masks_path))
    art = {}
    for slug in bundle.index["assets"]:
        for pose, suffix in (("perched", ""), ("flight", "-2")):
            path = bundle.resolve(slug, pose)  # re-checks the file's hash
            if path and slug + suffix in dims:
                art[slug + suffix] = str(path)
    # The chosen bundle's manifest, plus one per further region and the base
    # set an extension builds on.
    names, credits = {}, []
    for name in sorted(os.listdir(bundle.directory), key=lambda n: n != "manifest.json"):
        if name in ("index.json", "dims.json", "masks.json", "selection.json") or not name.endswith(".json"):
            continue
        manifest = json.load(open(os.path.join(bundle.directory, name)))
        for bird in manifest.get("species", []):
            names.setdefault(capture.slugify(bird["scientific_name"]),
                             (bird["scientific_name"], bird.get("common_name", "")))
        credit = (f"{manifest['name']} ({manifest.get('coverage', {}).get('label', manifest['id'])}) by "
                  f"{manifest['attribution']['creator']}, {manifest['license']['spdx']}")
        if credit not in credits:
            credits.append(credit)
    return dims, masks, art, names, "; ".join(credits)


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


def label_record(tile):
    """One captured label: where it sits relative to its bird, its ink, and
    the boxes the packer must keep clear."""
    ix, iy, iw, ih = tile["img"]
    lx, ly, lw, lh = tile["label"]
    d = capture.DSF
    box = (int(lx * d) - 2, int(ly * d) - 2, int((lx + lw) * d + 0.999) + 2, int((ly + lh) * d + 0.999) + 2)
    ink = tile["shot"].crop(box).getchannel("A")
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
    hand = os.path.join(capture.FRONTEND, "fonts", "Caveat.ttf")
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


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--art-px", type=int, default=320, help="longest side of stored artwork")
    ap.add_argument("--quality", type=int, default=58, help="JPEG quality of stored artwork")
    ap.add_argument("--title", default="Avian Visitors")
    ap.add_argument("--subtitle", default="Heard Today")
    ap.add_argument("--year-title", default="A Year in Birds", help="the headline on New Year's Day")
    ap.add_argument("--no-flight", action="store_true", help="leave out flight poses (halves the pack)")
    ap.add_argument("--only", help="comma-separated slugs, for a quick test pack")
    ap.add_argument("--bundle", action="append", metavar="ID",
                    default=[b for b in os.environ.get("PACK_BUNDLES", "").replace(",", " ").split() if b],
                    help="draw this bundle from avianvisitors.com/bundles; repeat for several regions "
                         "of one style (default: $PACK_BUNDLES)")
    ap.add_argument("--more", metavar="FILE", help="add the birds this file names, where the pack lacks them")
    ap.add_argument("--bundle-cache", metavar="DIR", help="keep downloaded bundles here between builds")
    ap.add_argument("--bundle-only", action="store_true",
                    help="leave the built-in birds out: for a bundle that is a whole region of its own")
    ap.add_argument("--max-bytes", type=int, default=PARTITION, help="refuse a pack larger than the frame's flash")
    args = ap.parse_args()
    more = None
    if args.more:
        more = [line.split("#")[0].strip() for line in open(args.more)]
        more = [name for name in more if name]

    dims = json.load(open(os.path.join(capture.FRONTEND, "dims.json")))
    masks = json.load(open(os.path.join(capture.FRONTEND, "masks.json")))
    art = {slug: os.path.join(capture.ART, slug + ".png") for slug in dims}
    english = json.load(open(os.path.join(capture.UPSTREAM, "model", "l18n", "labels_en.json")))
    named = {capture.slugify(sci): (sci, com) for sci, com in english.items()}
    named.update(EXTRA_NAMES)
    built_in = {k for k in dims if not k.endswith("-2") and k in masks}
    scratch = None
    cache = args.bundle_cache
    if (args.bundle or more) and not cache:
        scratch = tempfile.TemporaryDirectory(prefix="bundles-")
        cache = scratch.name

    def add(bundles, root, only=None):
        """Puts the bundles' birds with the others, in place of any already
        there. With `only`, just those of its birds that are not. Returns the
        birds added."""
        b_dims, b_masks, b_art, b_names, credit = install_bundles(bundles, root, only)
        birds = {slug for slug in b_art if not slug.endswith("-2")}
        if only:
            birds -= set(dims)
        nameless = sorted(b for b in birds if b not in named and not b_names.get(b, ("", ""))[1])
        birds -= set(nameless)
        for base in birds:
            named.setdefault(base, b_names.get(base))
            # The built-in file for this bird may be under an older name: use only one.
            for old in [o for o, (sci, _) in EXTRA_NAMES.items() if o != base and capture.slugify(sci) == base]:
                for table in (dims, masks, art):
                    table.pop(old, None)
                    table.pop(old + "-2", None)
            for slug in (base, base + "-2"):
                if slug in b_art:
                    dims[slug], masks[slug], art[slug] = b_dims[slug], b_masks[slug], b_art[slug]
                else:
                    # No flight pose in the bundle: the bird stays perched rather
                    # than fly in the built-in style.
                    for table in (dims, masks, art):
                        table.pop(slug, None)
        print(f"bundle: {credit}")
        print(f"bundle: {len(birds)} birds, {len(birds - built_in)} of them not built in")
        if nameless:
            print("bundle: left out, no English name: " + ", ".join(nameless))
        return birds

    drawn = add(args.bundle, cache) if args.bundle else set()
    if more:
        drawn |= add([MORE_BIRDS_FROM], os.path.join(cache, "more"), more)
    bases = sorted(k for k in dims if not k.endswith("-2") and k in masks)
    if args.bundle and args.bundle_only:
        bases = [b for b in bases if b in drawn]
    if args.only:
        bases = [b for b in bases if b in args.only.split(",")]
    missing = [b for b in bases if b not in named]
    if missing:
        raise SystemExit("no English name for: " + ", ".join(missing))
    species = [{"sci": named[b][0], "com": named[b][1], "n": 100, "slug": b} for b in bases]

    cap = capture.Capturer((dims, masks), art) if drawn else capture.Capturer()
    labels = {}    # slug -> {page size: label record}
    crowding = {}  # slug -> {page size: how far its letters run together}
    collage_size = None

    def capture_labels(birds, flight, size, page):
        """Captures `birds` on pages of `page` birds, for the labels of page
        size `size`. Keeps the clearest capture of each."""
        nonlocal collage_size
        for at in range(0, len(birds), page):
            batch = birds[at:at + page]
            if len(batch) < page:  # pad the tail so its tiles match the size class
                batch = batch + [s for s in species if s not in batch][:page - len(batch)]
            layout, _ = cap.page([{k: s[k] for k in ("sci", "com", "n")} for s in batch], flight=flight)
            collage_size = layout["client"]
            by_sci = {s["sci"]: s["slug"] for s in batch}
            for tile in layout["tiles"]:
                slug = by_sci[tile["sci"]] + ("-2" if flight else "")
                if tile["label"] is None or tile["img"][2] < 1:
                    continue
                if tile["crowding"] >= crowding.setdefault(slug, {}).get(size, float("inf")):
                    continue
                rec = label_record(tile)
                if rec:
                    labels.setdefault(slug, {})[size] = rec
                    crowding[slug][size] = tile["crowding"]

    for flight in (False,) if args.no_flight else (False, True):
        for size in PAGE_SIZES:
            capture_labels(species, flight, size, size)
            crowded = []
            for page in (None,) + OTHER_SIZES[size]:
                if page:
                    capture_labels(crowded, flight, size, page)
                crowded = [s for s in species
                           if crowding.get(s["slug"] + "-2" * flight, {}).get(size, 0) > CROWDED]
                if page is None:
                    first = len(crowded)
            print(f"captured labels: {'flight' if flight else 'perched'}, {size} per page; "
                  f"{first} crowded, {len(crowded)} after another look", flush=True)
    # A name still crowded at one size gives way to the same name at another,
    # which the frame scales; the smaller two stand in only for each other.
    for slug, have in labels.items():
        for size, other in ((24, 9), (9, 24), (3, 9)):
            if size in have and other in have and crowding[slug][size] > CROWDED >= crowding[slug][other]:
                del have[size]

    d = capture.DSF

    def heading(first, headline):
        layout, shot = cap.page([species[0]], title=first, subtitle=headline)
        x, y, w, h = layout["head"][0]
        head = shot.crop((int(x * d), int(y * d), int((x + w) * d), int((y + h) * d)))
        return image_record(head.crop(head.getchannel("A").getbbox()), 92)

    title = heading(args.title, args.subtitle)
    # The headline alone, for owners who turn the small first line off.
    headline = heading("", args.subtitle)
    # Both again for New Year's Day, kept among the sprites: "~" sorts after any slug.
    extras = [(b"~year", heading(args.title, args.year_title)), (b"~year-headline", heading("", args.year_title))]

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
            if slug not in art:
                continue
            picture = Image.open(art[slug]).convert("RGBA")
            scale = args.art_px / max(picture.size)
            picture = picture.resize((max(1, round(picture.width * scale)), max(1, round(picture.height * scale))),
                                     Image.LANCZOS)
            mask = masks[slug]
            bits = base64.b64decode(mask["bits"])
            recs = [labels.get(slug, {}).get(size) for size in PAGE_SIZES]
            recs = [r for r in recs if r]
            body = struct.pack("<HHHHHB", dims[slug][0], dims[slug][1], mask["w"], mask["h"], len(bits), len(recs))
            body += bits + b"".join(struct.pack("<I", len(r)) + r for r in recs) + image_record(picture, args.quality)
            sprites.append((slug.encode(), body))
    unlabelled = [s.decode() for s, _ in sprites if s.decode() not in labels]
    if unlabelled:
        print("no label captured for:", ", ".join(unlabelled))

    sprites += extras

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
    if offset > args.max_bytes:
        raise SystemExit(f"the pack would be {offset / 1e6:.2f} MB and the frame holds {args.max_bytes / 1e6:.2f} MB: "
                         "--no-flight about halves it, and a smaller --art-px trims it further")
    with open(args.out, "wb") as f:
        f.write(header + table + index + b"".join(parts))
    print(f"{args.out}: id {pack_id.hex()}, {len(sprites)} sprites, {offset / 1e6:.2f} MB "
          f"(title {len(title) // 1024} KB, empty {len(empty) // 1024} KB, setup {len(screen) // 1024} KB)")


if __name__ == "__main__":
    main()
