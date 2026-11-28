"""Upstream's website, served from BirdWeather data.

Upstream's site is a static frontend plus PHP endpoints that query the
BirdNET-Pi detections database. There is no BirdNET-Pi here, so this module
keeps a database of the same shape filled from BirdWeather's public
detections, for the same station or area the frame draws, and runs upstream's
PHP against it unmodified. Only the read-only endpoints the public pages use
are reachable; everything under upstream's admin menu is left out.
"""
from __future__ import annotations

import http.client
import json
import math
import mimetypes
import os
import re
import sqlite3
import subprocess
import threading
import time
import urllib.request
from collections import OrderedDict
from datetime import datetime, timedelta, timezone

import birdweather  # upstream frame/birdweather.py; app.py puts it on the path

ROOT = os.environ.get("AVIAN_ROOT", "/opt/AvianVisitors")
FRONTEND = os.path.join(ROOT, "avian", "frontend")
ASSETS = os.path.join(ROOT, "avian", "assets")
# Where upstream's PHP looks for it.
DB = os.path.join(ROOT, "scripts", "birds.db")
SITE_CONF = "/etc/birdnet/birdnet.conf"
PHP_PORT = int(os.environ.get("PHP_PORT", "8097"))
MEDIA = "https://media.birdweather.com/"

# The read-only endpoints the public pages call.
PUBLIC_API = frozenset(("birdnet-api.php", "wiki.php", "cutout.php", "bundle-assets.php"))
AREA_MILES = 15          # the first radius the frame tries for a ZIP
BACKFILL_DAYS = int(os.environ.get("SITE_BACKFILL_DAYS", "7"))
# Detections older than this are dropped, except each species' first and best,
# so the life list keeps its dates.
RETAIN_DAYS = int(os.environ.get("SITE_RETAIN_DAYS", "90"))
PAGE = 500
BIRDS = 'classifications: ["avian"], '   # BirdWeather also hears frogs and engines
OVERLAP = timedelta(hours=3)   # stations upload late; re-read this far back
MAX_MEDIA = 12_000_000

# The site has no station owner signed in, so the admin menu has nothing to show.
HIDE_ADMIN = b"<style>#menuShell{display:none!important}</style></head>"

SCHEMA = """
CREATE TABLE IF NOT EXISTS detections (
  Date DATE, Time TIME, Sci_Name VARCHAR(100) NOT NULL, Com_Name VARCHAR(100) NOT NULL,
  Confidence FLOAT, Lat FLOAT, Lon FLOAT, Cutoff FLOAT, Week INT, Sens FLOAT, Overlap FLOAT,
  File_Name VARCHAR(100) NOT NULL, bw_id INTEGER);
CREATE INDEX IF NOT EXISTS detections_Com_Name ON detections (Com_Name);
CREATE INDEX IF NOT EXISTS detections_Sci_Name ON detections (Sci_Name);
CREATE INDEX IF NOT EXISTS detections_Date_Time ON detections (Date DESC, Time DESC);
CREATE UNIQUE INDEX IF NOT EXISTS detections_bw_id ON detections (bw_id);
CREATE TABLE IF NOT EXISTS bw_ingest (key TEXT PRIMARY KEY, value TEXT NOT NULL);
"""

QUERY = """
query SiteDetections($after: String) {
  detections(period: {count: %d, unit: "day"}, %s, first: %d, after: $after) {
    pageInfo { hasNextPage endCursor }
    nodes { id timestamp confidence coords { lat lon }
            species { scientificName commonName } soundscape { url } }
  }
}
"""


def area(cfg):
    """The GraphQL filter for what the frame draws, or None if it is not BirdWeather."""
    if cfg.get("species_source") != "birdweather":
        return None
    station = cfg.get("bw_station_id")
    if station not in (None, "", 0):
        return BIRDS + "stationIds: [%s]" % birdweather.station_id(station)
    if not cfg.get("zip"):
        return None
    lat, lon = birdweather.geocode(str(cfg["zip"]), cfg.get("bw_country") or "us")
    (ne_lat, ne_lon), (sw_lat, sw_lon) = birdweather.bbox(lat, lon, AREA_MILES)
    return BIRDS + "ne: {lat: %f, lon: %f}, sw: {lat: %f, lon: %f}" % (ne_lat, ne_lon, sw_lat, sw_lon)


def posix_tz(offset):
    """A fixed-offset TZ value (POSIX signs run backwards) for SQLite's 'localtime'."""
    minutes = int(offset.total_seconds() // 60)
    sign, minutes = ("-" if minutes >= 0 else "+"), abs(minutes)
    name = "%s%02d%02d" % ("+" if sign == "-" else "-", minutes // 60, minutes % 60)
    return "<%s>%s%d:%02d" % (name, sign, minutes // 60, minutes % 60)


class Site:
    def __init__(self, log):
        self.log = log
        self.wake = threading.Event()
        self.php = None
        self.php_tz = None
        self.php_lock = threading.Lock()
        self.media_cache = OrderedDict()
        self.media_lock = threading.Lock()
        self.status = "starting"
        self.pruned_on = None

    # ---- detections database -------------------------------------------------

    def _db(self):
        os.makedirs(os.path.dirname(DB), exist_ok=True)
        db = sqlite3.connect(DB, timeout=30)
        db.executescript(SCHEMA)
        return db

    @staticmethod
    def _get(db, key):
        row = db.execute("SELECT value FROM bw_ingest WHERE key = ?", (key,)).fetchone()
        return row and row[0]

    @staticmethod
    def _put(db, key, value):
        db.execute("INSERT INTO bw_ingest(key, value) VALUES(?, ?) "
                   "ON CONFLICT(key) DO UPDATE SET value = excluded.value", (key, value))

    def ingest(self, cfg):
        where = area(cfg)
        db = self._db()
        try:
            if where is None:
                self.status = "the frame's source is not BirdWeather; the site has no detections"
                return
            if self._get(db, "area") != where:
                with db:
                    db.execute("DELETE FROM detections")
                    db.execute("DELETE FROM bw_ingest")
                    self._put(db, "area", where)
            now = datetime.now(timezone.utc)
            newest = self._get(db, "newest")
            if newest and self._get(db, "backfilled"):
                horizon = datetime.fromisoformat(newest) - OVERLAP
            else:
                horizon = now - timedelta(days=BACKFILL_DAYS)
            days = max(1, math.ceil((now - horizon).total_seconds() / 86400) + 1)
            query = QUERY % (days, where, PAGE)
            after, added, pages = None, 0, 0
            while pages < 4000:
                data = birdweather._graphql(query, 60, {"after": after}, strict=True)["data"]["detections"]
                rows, oldest = [], None
                for node in data["nodes"]:
                    stamp = datetime.fromisoformat(node["timestamp"])
                    oldest = stamp if oldest is None or stamp < oldest else oldest
                    species = node.get("species") or {}
                    sci = species.get("scientificName")
                    if not sci:
                        continue
                    if newest is None or stamp > datetime.fromisoformat(newest):
                        newest = stamp.isoformat()
                    url = (node.get("soundscape") or {}).get("url") or ""
                    coords = node.get("coords") or {}
                    rows.append((
                        stamp.strftime("%Y-%m-%d"), stamp.strftime("%H:%M:%S"), sci,
                        species.get("commonName") or sci, node.get("confidence"),
                        coords.get("lat"), coords.get("lon"),
                        url[len(MEDIA):] if url.startswith(MEDIA) else "", int(node["id"]),
                    ))
                with db:
                    cursor = db.executemany(
                        "INSERT OR IGNORE INTO detections(Date, Time, Sci_Name, Com_Name, Confidence, "
                        "Lat, Lon, File_Name, bw_id) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)", rows)
                    added += cursor.rowcount
                    if newest:
                        self._put(db, "newest", newest)
                pages += 1
                if not data["pageInfo"]["hasNextPage"] or oldest is None or oldest < horizon:
                    break
                after = data["pageInfo"]["endCursor"]
                if pages % 20 == 0:
                    self.status = f"reading BirdWeather: {added} detections so far"
                time.sleep(0.25)  # a first read is hundreds of pages; do not hammer a free API
            with db:
                self._put(db, "backfilled", "1")
            self._prune(db)
            total = db.execute("SELECT COUNT(*) FROM detections").fetchone()[0]
            self.status = f"{total} detections; {added} new at {time.strftime('%H:%M')}"
            if added:
                self.log(f"site: {added} new detections, {total} kept")
            if newest:
                self._serve_in(datetime.fromisoformat(newest).utcoffset())
        finally:
            db.close()

    def _prune(self, db):
        today = time.strftime("%Y-%m-%d")
        if self.pruned_on == today:
            return
        self.pruned_on = today
        cutoff = (datetime.now() - timedelta(days=RETAIN_DAYS)).strftime("%Y-%m-%d")
        with db:
            # SQLite returns the rowid of the row that holds the MIN / MAX.
            db.execute(
                "DELETE FROM detections WHERE Date < ? "
                "AND rowid NOT IN (SELECT rowid FROM (SELECT rowid, MIN(Date||' '||Time) "
                "                  FROM detections GROUP BY Sci_Name)) "
                "AND rowid NOT IN (SELECT rowid FROM (SELECT rowid, MAX(Confidence) "
                "                  FROM detections GROUP BY Sci_Name))", (cutoff,))

    def loop(self, config, seconds):
        self._serve_in(None)
        while True:
            self.wake.clear()
            try:
                self.ingest(config())
            except Exception as e:
                self.status = f"BirdWeather read failed: {type(e).__name__}: {e}"
                self.log("site:", self.status)
            self.wake.wait(seconds)

    # ---- upstream's PHP --------------------------------------------------------

    def _start_php(self, tz):
        if self.php is not None and self.php.poll() is None:
            if tz == self.php_tz:
                return
            self.php.terminate()
            self.php.wait(10)
        self._db().close()  # the file must exist before PHP opens it read-only
        env = dict(os.environ, PHP_CLI_SERVER_WORKERS="4")
        if tz:
            env["TZ"] = tz
        self.php = subprocess.Popen(
            ["php", "-S", f"127.0.0.1:{PHP_PORT}", "-t", ROOT], cwd=ROOT, env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.php_tz = tz
        for _ in range(50):  # until it accepts connections
            try:
                http.client.HTTPConnection("127.0.0.1", PHP_PORT, timeout=1).connect()
                return
            except OSError:
                time.sleep(0.1)

    def _serve_in(self, offset):
        """Run PHP in the station's time zone: upstream's queries ask SQLite
        for local 'now', and the detections carry station-local times."""
        with self.php_lock:
            self._start_php(posix_tz(offset) if offset is not None else self.php_tz or os.environ.get("TZ", ""))

    def api(self, name, query, client, headers):
        """Proxy one public endpoint. Returns (status, headers, body) or None."""
        if name not in PUBLIC_API:
            return None
        self._serve_in(None)  # restarts it if it died
        # A forwarding header marks the request as remote, so upstream never
        # treats a visitor as the station owner on the local network.
        send = {"X-Forwarded-For": client, "Host": "site.invalid"}
        for key in ("If-None-Match", "Accept"):
            if headers.get(key):
                send[key] = headers[key]
        conn = http.client.HTTPConnection("127.0.0.1", PHP_PORT, timeout=60)
        try:
            conn.request("GET", f"/avian/api/{name}" + (f"?{query}" if query else ""), headers=send)
            reply = conn.getresponse()
            body = reply.read()
            keep = [(k, v) for k, v in reply.getheaders()
                    if k.lower() in ("content-type", "cache-control", "etag", "last-modified")]
            return reply.status, keep, body
        finally:
            conn.close()

    # ---- recordings and static files ------------------------------------------

    def recording(self, query):
        """The soundscape a page asked for: by file on a species page, or by
        species (optionally one detection) from a bird card, which gets that
        species' most confident recording as it would upstream."""
        name = query.get("file", [""])[0]
        sci = query.get("sci", [""])[0]
        if not name and sci:
            detection = query.get("detection", [""])[0]
            db = sqlite3.connect(f"file:{DB}?mode=ro", uri=True, timeout=10)
            try:
                row = None
                if detection.isdigit():
                    row = db.execute("SELECT File_Name FROM detections WHERE rowid = ? AND Sci_Name = ? "
                                     "AND File_Name != ''", (int(detection), sci)).fetchone()
                row = row or db.execute(
                    "SELECT File_Name FROM detections WHERE Sci_Name = ? AND File_Name != '' "
                    "ORDER BY Confidence DESC, Date DESC, Time DESC LIMIT 1", (sci,)).fetchone()
            finally:
                db.close()
            name = row[0] if row else ""
        return self._soundscape(name)

    def _soundscape(self, name):
        """Relayed from BirdWeather so the page can also draw the spectrogram
        from the samples. Returns (content_type, bytes) or None."""
        if not re.fullmatch(r"soundscapes/[0-9]+/[A-Za-z0-9_.-]+\.(flac|mp3|wav|m4a|ogg)", name or ""):
            return None
        with self.media_lock:
            hit = self.media_cache.get(name)
            if hit:
                self.media_cache.move_to_end(name)
                return hit
        request = urllib.request.Request(MEDIA + name, headers={"User-Agent": "AvianVisitors-frame/1.0"})
        try:
            with urllib.request.urlopen(request, timeout=30) as reply:
                body = reply.read(MAX_MEDIA + 1)
                kind = reply.headers.get_content_type()
        except Exception:
            return None
        if len(body) > MAX_MEDIA:
            return None
        if not kind.startswith("audio/"):
            kind = mimetypes.guess_type(name)[0] or "audio/flac"
        with self.media_lock:
            self.media_cache[name] = (kind, body)
            while len(self.media_cache) > 12:
                self.media_cache.popitem(last=False)
        return kind, body

    @staticmethod
    def page(path):
        """A file of upstream's frontend or artwork. Returns (content_type, bytes) or None."""
        relative = "index.html" if path in ("", "/") else path.lstrip("/")
        base = FRONTEND
        if relative.startswith("avian/assets/"):  # the pages also link the repo's artwork
            base, relative = ASSETS, relative[len("avian/assets/"):]
        full = os.path.realpath(os.path.join(base, relative))
        if not full.startswith(os.path.realpath(base) + os.sep) or not os.path.isfile(full):
            return None
        with open(full, "rb") as f:
            body = f.read()
        if base is FRONTEND and relative == "index.html":
            body = body.replace(b"</head>", HIDE_ADMIN, 1)
        return mimetypes.guess_type(full)[0] or "application/octet-stream", body


def write_site_name(name):
    """Upstream reads the site's name from BirdNET-Pi's config file."""
    name = re.sub(r"[^A-Za-z0-9 _.,'-]", "", name or "")[:60].strip() or "Avian Visitors"
    try:
        os.makedirs(os.path.dirname(SITE_CONF), exist_ok=True)
        with open(SITE_CONF, "w", encoding="utf-8") as f:
            f.write('SITE_NAME="%s"\n' % name)
    except OSError:
        pass
