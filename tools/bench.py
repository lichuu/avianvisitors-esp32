#!/usr/bin/env python3
"""Drive a frame running the bench firmware over USB, and take screenshots of
what it would put on the panel.

    uv run --with pyserial --with pillow tools/bench.py status
    uv run --with pyserial --with pillow tools/bench.py "set station 12345" run
    uv run --with pyserial --with pillow tools/bench.py shot frame.png
    uv run --with pyserial --with pillow tools/bench.py "birds Cyanocitta cristata=251;Corvus brachyrhynchos=51" shot demo.png

Each argument is one console command (see `help`), run in order. `shot FILE`
fetches the picture the frame is holding and saves it as a PNG in roughly the
panel's own colours. Flash the firmware first:

    cd firmware && uvx platformio run -e bench -t upload -t uploadassets
"""
from __future__ import annotations

import argparse
import os
import sys
import termios
import time
import zlib

import serial

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "server"))
import panel  # noqa: E402  (the same unpacking the render host's preview uses)


def connect(port):
    """Open the port without resetting the board.

    The ESP32-S3's USB port resets the chip when the two modem lines pass
    through one particular combination, and dropping them one after the other
    does exactly that. So they are left as the kernel sets them on open (both
    raised), and the port is told not to drop them when it closes.
    """
    link = serial.Serial(port, 115200, timeout=0.2)
    attributes = termios.tcgetattr(link.fd)
    attributes[2] &= ~termios.HUPCL
    termios.tcsetattr(link.fd, termios.TCSANOW, attributes)
    return link


def read_line(link, deadline):
    line = b""
    while time.time() < deadline:
        byte = link.read(1)
        if not byte:
            continue
        if byte == b"\n":
            return line.decode("utf-8", "replace").rstrip("\r")
        line += byte
    raise TimeoutError("the frame stopped answering")


def command(link, text, timeout, quiet=False):
    """Send one command; return its output lines. Raises on ERR or silence."""
    link.reset_input_buffer()
    link.write(text.encode() + b"\n")
    deadline, lines = time.time() + timeout, []
    while True:
        line = read_line(link, deadline)
        if line == "OK":
            return lines
        if line.startswith("ERR "):
            raise RuntimeError(f"{text.split()[0]}: {line[4:]}")
        lines.append(line)
        if not quiet:
            print("  " + line)


def shot(link, path, upside_down=False):
    link.reset_input_buffer()
    link.write(b"shot\n")
    deadline = time.time() + 60
    while True:
        line = read_line(link, deadline)
        if line.startswith("ERR "):
            raise RuntimeError("shot: " + line[4:])
        if line.startswith("FRAME "):
            _, size, crc = line.split()
            size, crc = int(size), int(crc, 16)
            break
    data = bytearray()
    while len(data) < size:
        if time.time() > deadline:
            raise TimeoutError(f"only {len(data)} of {size} bytes arrived")
        data += link.read(min(65536, size - len(data)))
    if zlib.crc32(data) != crc:
        raise RuntimeError("the picture arrived damaged (checksum mismatch)")
    while read_line(link, deadline) != "OK":
        pass
    image = panel.unpack(bytes(data))
    if upside_down:
        image = image.rotate(180)
    image.save(path)
    inks = sorted({b >> 4 for b in data} | {b & 15 for b in data})
    print(f"  saved {path}: {image.width}x{image.height}, ink codes {inks}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--timeout", type=float, default=240, help="seconds to wait for a command (a refresh takes a while)")
    parser.add_argument("--quiet-secrets", action="store_true", help="do not echo the commands (for `set password ...`)")
    parser.add_argument("commands", nargs="+", help="console commands; `shot FILE` saves a screenshot")
    args = parser.parse_args()
    link = connect(args.port)
    try:
        todo = list(args.commands)
        while todo:
            text = todo.pop(0)
            if text == "shot" and todo:
                print("> shot")
                shot(link, todo.pop(0))
            elif text.startswith("shot "):
                print("> shot")
                shot(link, text.split(None, 1)[1])
            else:
                print("> " + ("(hidden)" if args.quiet_secrets else text))
                command(link, text, args.timeout)
    finally:
        link.close()


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, TimeoutError, serial.SerialException) as problem:
        sys.exit(f"bench: {problem}")
