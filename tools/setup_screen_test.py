#!/usr/bin/env python3
"""Checks that setup_screen.swap() gives the pack build_pack.py would have
written with the other setup screen."""
import hashlib
import struct

from setup_screen import swap


def pack(screen, sprites):
    """As the end of build_pack.py's main() does it."""
    blobs = (b"title" * 9, b"empty" * 5, screen, b"headline" * 7, b"font" * 11)
    pack_id = hashlib.md5(b"".join(blobs) + b"".join(slug + body for slug, body in sprites)).digest()
    header = struct.pack("<4sHHHH4fBB3B3B16s", b"AVPK", 1, len(sprites), 900, 1200, 1, 2, 3, 4, 5, 6,
                         236, 234, 223, 0, 0, 0, pack_id)
    offset = len(header) + 8 * len(blobs) + 44 * len(sprites)
    table = index = b""
    for blob in blobs:
        table += struct.pack("<II", offset, len(blob))
        offset += len(blob)
    for slug, body in sprites:
        index += struct.pack("<40sI", slug, offset)
        offset += len(body)
    return header + table + index + b"".join(blobs) + b"".join(body for _, body in sprites)


birds = [(b"cyanocitta-cristata", b"\x01jay\0" * 40), (b"cyanocitta-cristata-2", b"flying" * 31), (b"~year", b"y" * 17)]
for old, new in ((b"old" * 50, b"a longer screen" * 40), (b"old" * 50, b"short"), (b"old" * 50, b"new" * 50)):
    assert swap(pack(old, birds), new) == pack(new, birds), (len(old), len(new))
print("ok")
