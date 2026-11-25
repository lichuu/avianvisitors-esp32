"""RGB image -> native pixels for the 13.3" Spectra 6 panel (EL133UF1 / T133A01).

This is the step Pimoroni's Inky library does on the upstream frame Pi
(`Inky.set_image`): blend the ink palette by `saturation`, Floyd-Steinberg
dither to the six inks, and remap to the controller's colour codes. The frame
gets the result as-is: 1200x1600, row-major from the top-left, two pixels per
byte with the left pixel in the high nibble.
"""
from __future__ import annotations

from PIL import Image

WIDTH, HEIGHT = 1200, 1600
FRAME_BYTES = WIDTH * HEIGHT // 2

# Ink order: black, white, yellow, red, blue, green. Values are the Inky
# library's, so `saturation` means the same thing it does upstream.
DESATURATED = [(0, 0, 0), (255, 255, 255), (255, 255, 0), (255, 0, 0), (0, 0, 255), (0, 255, 0)]
SATURATED = [(0, 0, 0), (161, 164, 165), (208, 190, 71), (156, 72, 75), (61, 59, 94), (58, 91, 70)]
# The controller's code for each ink; 4 is unused.
CODES = (0, 1, 2, 3, 5, 6)
# Roughly how the inks look on the panel, from upstream's --preview.
PREVIEW = [(26, 26, 28), (236, 234, 223), (198, 176, 74), (165, 60, 56), (49, 71, 130), (58, 110, 72)]


def palette(saturation: float) -> list[int]:
    saturation = float(saturation)
    if not 0 <= saturation <= 1:
        raise ValueError("saturation must be between 0 and 1")
    return [
        int(s * saturation + d * (1 - saturation))
        for sat, desat in zip(SATURATED, DESATURATED)
        for s, d in zip(sat, desat)
    ]


def pack(img: Image.Image, saturation: float) -> bytes:
    if img.size != (WIDTH, HEIGHT):
        raise ValueError(f"image must be {WIDTH}x{HEIGHT}, not {img.size[0]}x{img.size[1]}")
    inks = palette(saturation)
    pal = Image.new("P", (1, 1))
    # Pad the 256-entry palette with black so no pixel can land on a seventh colour.
    pal.putpalette(inks + inks[:3] * (256 - len(CODES)))
    indexed = img.convert("RGB").quantize(palette=pal, dither=Image.Dither.FLOYDSTEINBERG).tobytes()
    codes = bytes(CODES) + bytes([CODES[0]]) * (256 - len(CODES))
    pixels = indexed.translate(codes)
    return bytes(left << 4 | right for left, right in zip(pixels[0::2], pixels[1::2]))


def unpack(data: bytes) -> Image.Image:
    """Approximately what the panel will show."""
    if len(data) != FRAME_BYTES:
        raise ValueError(f"frame must be {FRAME_BYTES} bytes, not {len(data)}")
    index = {code: i for i, code in enumerate(CODES)}
    pixels = bytearray(WIDTH * HEIGHT)
    pixels[0::2] = bytes(index[b >> 4] for b in data)
    pixels[1::2] = bytes(index[b & 0x0F] for b in data)
    img = Image.frombytes("P", (WIDTH, HEIGHT), bytes(pixels))
    img.putpalette([c for ink in PREVIEW for c in ink])
    return img
