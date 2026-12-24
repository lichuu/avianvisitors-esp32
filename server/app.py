#!/usr/bin/env python3
"""Render host for the ESP32 AvianVisitors frame.

Upstream's frame Pi does two jobs: it renders the collage in headless Chromium
and it drives the panel. An ESP32 can only do the second, so this service does
the first. It runs upstream's own `frame/` code, unmodified, from the same
`config.toml`, converts the matted 1200x1600 result to the panel's native
pixels, and serves them over HTTP. The frame keeps upstream's refresh rules:
it redraws only when the signature changes or a heal is due.

It listens on two ports. PORT is safe to publish: it is what the frame and
visitors reach, and nothing on it changes the frame or its settings.

  GET /            upstream's website, its API answered by website.py
  GET /meta        key=value lines the frame polls: signature, checksum, cadence
  GET /frame.bin   960000 bytes of panel pixels (?sig= pins the expected frame)
  GET /frame.png   what the panel will show
  GET /firmware.bin   the build the frame should run, if one was uploaded
  GET /ota/...     the standalone frame's signed update feed, if DATA/ota has one
  POST /report     a health report from a frame built with -D REPORT_URL (reports.py)

ADMIN_PORT is for the owner and should stay on the home network:

  GET /            settings page
  GET /status      JSON: current frame, last check, last error
  GET/POST /api/config, POST /api/check, POST /api/firmware   the settings page
  GET /debug       the frames' health reports; /api/debug has them as JSON
  POST /api/frame  leaves a change to its picture for a sleeping frame (reports.py)
  ...and the frame's endpoints above, so the settings page can show the frame
"""
from __future__ import annotations

import hashlib
import io
import json
import os
import re
import sys
import threading
import time
import traceback
import urllib.parse
import zlib
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import panel
import reports
import settings

sys.path.insert(0, os.environ.get("AVIAN_FRAME_DIR", "/opt/AvianVisitors/frame"))
import display  # noqa: E402  (upstream frame/display.py)
import shoot  # noqa: E402  (upstream)
from bundle_runtime import active_bundle  # noqa: E402  (upstream)

import website  # noqa: E402  (needs upstream's birdweather on the path)

# Upstream shoots at 2x for a collage that fills a small A5 mat opening. A bare
# panel shows it larger, so shoot at 3x and keep the detail. (4x would widen
# the title's inner gap past the 60px band mat_and_center splits on.)
shoot.shoot.__kwdefaults__["dsf"] = 3

CONFIG = os.environ.get("BIRDFRAME_CONFIG", "/config/config.toml")
DATA = os.environ.get("BIRDFRAME_DATA", "/data")
PORT = int(os.environ.get("PORT", "8099"))
ADMIN_PORT = int(os.environ.get("ADMIN_PORT", "8098"))
# How often this host looks for new birds, and how often the frame wakes to
# ask. Upstream's frame does both on one 15-minute timer.
CHECK_SECONDS = int(os.environ.get("CHECK_SECONDS", "600"))
POLL_SECONDS = 900
# An OTA app slot in the XIAO's default 8MB partition table.
MAX_FIRMWARE = 0x330000
UI = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ui.html")
DEBUG_PAGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "debug.html")

# Config that changes the rendered pixels. A change here must redraw the panel
# even when the birds have not changed, as `birdframe-names on` does upstream.
LOOK_KEYS = (
    "base_url", "species_source", "zip", "bw_station_id", "bw_days", "bw_country", "hours",
    "image", "image_url", "shoot", "shoot_title", "shoot_subtitle", "shoot_headline_px",
    "shoot_eyebrow_px", "shoot_lowercase", "shoot_mat", "shoot_small_floor", "shoot_count_exp",
    "bird_names", "mat", "opening", "saturation", "collage_frac",
)


def log(*parts):
    print(time.strftime("%Y-%m-%d %H:%M:%S"), *parts, flush=True)


def load_config():
    # Upstream's defaults suit its A5-matted frame; these fill a bare panel.
    # The titles are the ones upstream's installer writes; "" hides one.
    cfg = dict(display.DEFAULTS, poll_seconds=POLL_SECONDS, opening=0.95, collage_frac=0.9,
               shoot_title="Avian Visitors", shoot_subtitle="Heard Today")
    cfg.update(settings.read(CONFIG))
    return cfg


def store(name, payload):
    os.makedirs(DATA, exist_ok=True)
    tmp = os.path.join(DATA, name + ".tmp")
    with open(tmp, "wb") as f:
        f.write(payload)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, os.path.join(DATA, name))


def check_firmware(image):
    # 0xE9 opens every ESP32 app image.
    if not 0x8000 < len(image) <= MAX_FIRMWARE or image[0] != 0xE9:
        raise ValueError("not an ESP32 firmware.bin")


def renders_here(cfg):
    return cfg.get("species_source") == "birdweather" or bool(cfg["shoot"])


def species_signature(cfg, species, bundle):
    """Upstream's change signature, as display.run() builds it."""
    scope = display.birdweather_signature_scope(cfg) if cfg.get("species_source") == "birdweather" else ""
    sig = display.signature(species, scope)
    if bundle is not None:
        revision = bundle.reference.get("selection_revision", bundle.reference["revision"])
        sig = hashlib.sha256((sig + ":" + revision).encode()).hexdigest()[:16]
    return sig


# Bump when this file changes how a frame is laid out, so frames saved by an
# older build are re-rendered instead of served until the birds change.
RENDER_REV = 2


def frame_signature(species_sig, cfg):
    look = json.dumps([RENDER_REV] + [cfg.get(k) for k in LOOK_KEYS])
    return hashlib.sha256((species_sig + ":" + look).encode()).hexdigest()[:16]


class Frame:
    """The current frame, swapped whole so /meta and /frame.bin always agree."""

    def __init__(self):
        self.lock = threading.Lock()
        self.meta = None
        self.pixels = None
        self.png = None
        self.cfg = load_config()
        self.checked_at = 0
        self.checking = False
        self.wake = threading.Event()
        self.save_lock = threading.Lock()
        self.firmware = None      # (md5, bytes) the frame should run
        self.firmware_mtime = None
        self.seen = None          # the frame's last poll
        self.error = "no frame rendered yet"
        self.site = website.Site(log)
        self.site.name = self.cfg["shoot_title"] or "Avian Visitors"
        self._restore()

    def _restore(self):
        try:
            with open(os.path.join(DATA, "frame.json")) as f:
                meta = json.load(f)
            with open(os.path.join(DATA, "frame.bin"), "rb") as f:
                pixels = f.read()
            if len(pixels) != panel.FRAME_BYTES or zlib.crc32(pixels) != meta["crc"]:
                raise ValueError("saved frame does not match its checksum")
        except FileNotFoundError:
            return
        except Exception as e:
            log("ignoring saved frame:", e)
            return
        self._set(meta, pixels)

    def _set(self, meta, pixels):
        buf = io.BytesIO()
        panel.unpack(pixels).save(buf, "PNG")
        with self.lock:
            self.meta, self.pixels, self.png = meta, pixels, buf.getvalue()

    def publish(self, meta, pixels):
        store("frame.bin", pixels)
        store("frame.json", json.dumps(meta).encode())
        self._set(meta, pixels)

    def current_firmware(self):
        """The build in DATA/firmware.bin, however it got there: the upload
        endpoint writes it, and so can a copy or a bind mount."""
        path = os.path.join(DATA, "firmware.bin")
        try:
            mtime = os.stat(path).st_mtime_ns
            if mtime != self.firmware_mtime:
                with open(path, "rb") as f:
                    image = f.read()
                check_firmware(image)
                self.firmware, self.firmware_mtime = (hashlib.md5(image).hexdigest(), image), mtime
        except FileNotFoundError:
            self.firmware = self.firmware_mtime = None
        except ValueError as e:
            log("ignoring firmware.bin:", e)
            self.firmware, self.firmware_mtime = None, mtime
        return self.firmware

    def check(self):
        cfg = self.cfg = load_config()
        bundle = active_bundle(cfg.get("bundle_root"))
        drawable = None if bundle is None else bundle.drawable_slugs
        species = species_sig = None
        try:
            species = display.fetch_species(cfg, display._auth(cfg), drawable=drawable)
            species_sig = species_signature(cfg, species, bundle)
        except Exception as e:
            log("signature fetch failed:", e)
        current = self.meta
        if current is not None:
            if species_sig is not None and frame_signature(species_sig, cfg) == current["sig"]:
                return
            # Upstream treats a failed signature as "no change". A pre-rendered
            # image has no other signal, so that source is re-fetched instead.
            if species_sig is None and renders_here(cfg):
                return

        capture = {}
        img = display.obtain_image(cfg, species, bundle, capture=capture)
        if img.width * panel.HEIGHT != img.height * panel.WIDTH:
            img = display.fit_panel(img)
        if "species" in capture:
            species = capture["species"]
            species_sig = species_signature(cfg, species, bundle)
        display.COLLAGE_FRAC = cfg["collage_frac"]  # collage width within the opening
        # Upstream sizes the title block by height. Without its small first
        # line the headline alone would be scaled up until it ran off the panel.
        display.TITLE_H_FRAC = 0.065 if cfg["shoot_title"] else 0.036
        img = display.mat_and_center(img, cfg["mat"], cfg["opening"])
        pixels = panel.pack(img, cfg["saturation"])
        if species_sig is None:
            species_sig = hashlib.sha256(pixels).hexdigest()
        sig = frame_signature(species_sig, cfg)
        if current is not None and sig == current["sig"]:
            return
        self.publish({
            "sig": sig,
            "crc": zlib.crc32(pixels),
            "size": len(pixels),
            "rendered_at": int(time.time()),
            "species": None if species is None else len(species),
        }, pixels)
        log(f"new frame {sig}:", "unknown" if species is None else len(species), "species")

    def loop(self):
        while True:
            self.wake.clear()
            self.checking = True
            try:
                self.check()
                self.error = None
            except Exception as e:
                self.error = f"{type(e).__name__}: {e}"
                log("check failed; keeping the last frame")
                traceback.print_exc()
            self.checked_at = int(time.time())
            self.checking = False
            self.wake.wait(CHECK_SECONDS)

    def save(self, posted):
        with self.save_lock:
            settings.write(CONFIG, settings.apply(settings.read(CONFIG), posted))
        self.cfg = load_config()
        self.site.name = self.cfg["shoot_title"] or "Avian Visitors"
        self.wake.set()
        self.site.wake.set()


class Handler(BaseHTTPRequestHandler):
    frame: Frame
    reports: reports.Reports
    admin = False
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        log(self.address_string(), fmt % args)

    def _send(self, status, content_type, body, headers=()):
        self.send_response(status)
        for name, value in headers:
            self.send_header(name, value)
        if content_type:
            self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        if not any(name.lower() == "cache-control" for name, _ in headers):
            self.send_header("Cache-Control", "no-store")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _json(self, status, body):
        self._send(status, "application/json", json.dumps(body, indent=2).encode())

    def _text(self, status, text):
        self._send(status, "text/plain; charset=utf-8", text.encode())

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        frame = self.frame
        with frame.lock:
            meta, pixels, png = frame.meta, frame.pixels, frame.png
            firmware = frame.current_firmware()
        if self.admin and url.path == "/":
            with open(UI, "rb") as f:
                return self._send(200, "text/html; charset=utf-8", f.read())
        if self.admin and url.path == "/debug":
            with open(DEBUG_PAGE, "rb") as f:
                return self._send(200, "text/html; charset=utf-8", f.read())
        if self.admin and url.path == "/api/debug":
            try:
                limit = int(urllib.parse.parse_qs(url.query).get("limit", ["100"])[0])
            except ValueError:
                limit = 100
            return self._json(200, self.reports.listing(limit))
        if self.admin and url.path == "/status":
            return self._json(200, {
                "frame": meta, "checked_at": frame.checked_at, "checking": frame.checking,
                "error": frame.error, "check_seconds": CHECK_SECONDS,
                "server_time": datetime.now().astimezone().strftime("%H:%M %Z"),
                "now": int(time.time()), "seen": frame.seen,
                "firmware": firmware and firmware[0], "site": frame.site.status,
            })
        if url.path == "/firmware.bin":
            if firmware is None:
                return self._text(404, "no firmware uploaded\n")
            md5, image = firmware
            return self._send(200, "application/octet-stream", image, [("x-MD5", md5)])
        if self.admin and url.path == "/api/config":
            return self._json(200, settings.form(frame.cfg))
        if url.path not in ("/meta", "/frame.bin", "/frame.png"):
            return self._text(404, "not found\n") if self.admin else self._site(url)
        if meta is None:
            return self._text(503, f"{frame.error}\n")
        if url.path == "/frame.png":
            return self._send(200, "image/png", png)
        if url.path == "/frame.bin":
            want = urllib.parse.parse_qs(url.query).get("sig", [meta["sig"]])[0]
            if want != meta["sig"]:
                return self._text(409, "frame changed; fetch /meta again\n")
            return self._send(200, "application/octet-stream", pixels)
        running = urllib.parse.parse_qs(url.query).get("fw", [""])[0][:32]
        frame.seen = {"at": int(time.time()), "firmware": running, "sig": meta["sig"]}
        cfg = frame.cfg
        fields = {
            "sig": meta["sig"],
            "crc": f"{meta['crc']:08x}",
            "size": meta["size"],
            "now": int(time.time()),
            "quiet": int(display.in_quiet_hours(cfg, datetime.now().hour)),
            "heal_hours": cfg["heal_hours"],
            "rotate": cfg["rotate"],
            "poll": cfg["poll_seconds"],
        }
        if firmware:
            fields["fw"] = firmware[0]
        self._text(200, "".join(f"{k}={v}\n" for k, v in fields.items()))

    do_HEAD = do_GET

    def _site(self, url):
        site = self.frame.site
        query = urllib.parse.parse_qs(url.query)
        if url.path.startswith("/ota/"):
            # The standalone frame's update feed (tools/publish.py writes it):
            # a signed manifest and the files it names. Whatever is in DATA/ota.
            name = url.path[len("/ota/"):]
            found = None
            if re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,80}", name):
                try:
                    with open(os.path.join(DATA, "ota", name), "rb") as f:
                        found = ("application/json" if name.endswith(".json") else "application/octet-stream", f.read())
                except OSError:
                    pass
            # The manifest is small and must be fresh; the rest is named by its contents.
            age = 60 if name.startswith("manifest.") else 86400
            return self._ranged(found, [("Cache-Control", f"public, max-age={age}")])
        if url.path.startswith("/avian/api/"):
            name = url.path[len("/avian/api/"):]
            if name == "recording.php":
                return self._ranged(site.recording(query), [("Cache-Control", "public, max-age=86400")])
            if name == "cutout.php":
                return self._ranged(site.cutout(query), [("Cache-Control", "public, max-age=604800")])
            reply = site.api(name, query)
            if reply is None:
                return self._json(404, {"error": "not available on this site"})
            status, body = reply
            return self._send(status, "application/json; charset=utf-8", json.dumps(body).encode(),
                              [("Cache-Control", "public, max-age=30")])
        found = website.Site.file(url.path)
        return self._ranged(found, [("Cache-Control", "public, max-age=300")])

    def _ranged(self, found, headers):
        """Send a file, honouring a single byte range (Safari asks for audio that way)."""
        if found is None:
            return self._text(404, "not found\n")
        kind, body = found
        if kind.startswith(("text/", "application/javascript", "application/json")):
            kind += "; charset=utf-8"
        match = re.fullmatch(r"bytes=(\d*)-(\d*)", self.headers.get("Range", ""))
        if not match or not any(match.groups()):
            return self._send(200, kind, body, headers + [("Accept-Ranges", "bytes")])
        first, last = match.groups()
        if first == "":
            start, end = max(0, len(body) - int(last)), len(body) - 1
        else:
            start, end = int(first), min(int(last or len(body) - 1), len(body) - 1)
        if start > end:
            return self._send(416, kind, b"", [("Content-Range", f"bytes */{len(body)}")])
        self._send(206, kind, body[start:end + 1], headers + [
            ("Accept-Ranges", "bytes"), ("Content-Range", f"bytes {start}-{end}/{len(body)}")])

    def do_POST(self):
        frame = self.frame
        if self.path == "/report":
            return self._report()
        if not self.admin:
            self.close_connection = True
            return self._json(405, {"error": "read-only"})
        # Browsers cannot send JSON cross-site without a preflight this server
        # never answers, so another page cannot change the settings.
        self.close_connection = True  # an early error leaves the body unread
        kind = self.headers.get("Content-Type", "").split(";")[0].strip()
        upload = self.path == "/api/firmware"
        if kind != ("application/octet-stream" if upload else "application/json"):
            return self._json(415, {"error": "unsupported content type"})
        length = self._length()
        if not 0 < length <= (MAX_FIRMWARE if upload else 65536):
            return self._json(400, {"error": "bad request body"})
        body = self.rfile.read(length)
        if upload:
            try:
                check_firmware(body)
            except ValueError as e:
                return self._json(400, {"error": str(e)})
            store("firmware.bin", body)
            return self._json(200, {"firmware": hashlib.md5(body).hexdigest()})
        if self.path == "/api/check":
            frame.wake.set()
            return self._json(200, {"ok": True})
        if self.path == "/api/frame":
            try:
                return self._json(200, self.reports.ask(json.loads(body)))
            except ValueError as e:
                return self._json(400, {"error": str(e)})
        if self.path != "/api/config":
            return self._json(404, {"error": "not found"})
        try:
            frame.save(json.loads(body))
        except ValueError as e:
            return self._json(400, {"error": str(e)})
        except OSError as e:
            return self._json(500, {"error": f"could not write the config: {e}"})
        self._json(200, settings.form(frame.cfg))


    def _length(self):
        """The body's declared length; 0, which no caller accepts, if it is not a number."""
        try:
            return int(self.headers.get("Content-Length") or 0)
        except ValueError:
            return 0

    def _report(self):
        self.close_connection = True  # an early error leaves the body unread
        if self.headers.get("Content-Type", "").split(";")[0].strip() != "application/json":
            return self._json(415, {"error": "unsupported content type"})
        length = self._length()
        if not 0 < length <= reports.MAX_BODY:
            return self._json(400, {"error": "bad request body"})
        try:
            return self._json(200, self.reports.add(self.rfile.read(length)))
        except ValueError as e:
            return self._json(400, {"error": str(e)})


def main():
    frame = Frame()
    Handler.frame = frame
    Handler.reports = reports.Reports(os.path.join(DATA, "reports.db"))
    threading.Thread(target=frame.loop, daemon=True).start()
    threading.Thread(target=frame.site.loop, args=(load_config, CHECK_SECONDS), daemon=True).start()
    admin = type("AdminHandler", (Handler,), {"admin": True})
    threading.Thread(target=ThreadingHTTPServer(("", ADMIN_PORT), admin).serve_forever, daemon=True).start()
    log(f"site and frame on :{PORT}, settings on :{ADMIN_PORT}; checking every {CHECK_SECONDS}s")
    ThreadingHTTPServer(("", PORT), Handler).serve_forever()


if __name__ == "__main__":
    main()
