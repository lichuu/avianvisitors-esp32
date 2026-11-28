"""The website: a JSON API over BirdWeather detections, and the files of the
frontend in site/.

There is no BirdNET-Pi here, so this module keeps its own SQLite table of
detections, filled from BirdWeather's public API for the station or ZIP area
the frame draws. Everything it serves is read-only. The frontend reuses
upstream's artwork, silhouette masks and stamp designs straight from the
pinned checkout.
"""
from __future__ import annotations

import json
import math
import mimetypes
import os
import re
import sqlite3
import threading
import time
import urllib.request
from collections import OrderedDict
from datetime import datetime, timedelta, timezone

import birdweather  # upstream frame/birdweather.py; app.py puts it on the path

ROOT = os.environ.get("AVIAN_ROOT", "/opt/AvianVisitors")
UPSTREAM = os.path.join(ROOT, "avian", "frontend")     # masks, stamps, fonts
ASSETS = os.path.join(ROOT, "avian", "assets")
ART = os.path.join(ASSETS, "illustrations")
SITE = os.environ.get("SITE_DIR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "site", "dist"))
DB = os.path.join(os.environ.get("BIRDFRAME_DATA", "/data"), "site.db")
MEDIA = "https://media.birdweather.com/"

AREA_MILES = 15          # the first radius the frame tries for a ZIP
BACKFILL_DAYS = int(os.environ.get("SITE_BACKFILL_DAYS", "7"))
# Detections older than this are dropped, except each species' first and best,
# so the life list keeps its dates.
RETAIN_DAYS = int(os.environ.get("SITE_RETAIN_DAYS", "90"))
PAGE = 500
BIRDS = 'classifications: ["avian"], '   # BirdWeather also hears frogs and engines
OVERLAP = timedelta(hours=3)   # stations upload late; re-read this far back
MAX_MEDIA = 12_000_000
WINDOWS = (1, 12, 24, 168, 0)  # hours; 0 is everything kept
ART_WIDTHS = (320, 640)
STAMP = "%Y-%m-%d %H:%M:%S"

SCHEMA = """
CREATE TABLE IF NOT EXISTS detections (
  id INTEGER PRIMARY KEY, day TEXT NOT NULL, time TEXT NOT NULL, sci TEXT NOT NULL,
  com TEXT NOT NULL, confidence REAL, file TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS detections_when ON detections (day, time);
CREATE INDEX IF NOT EXISTS detections_sci ON detections (sci, day, time);
CREATE TABLE IF NOT EXISTS about (sci TEXT PRIMARY KEY, body TEXT NOT NULL, fetched INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS bw_ingest (key TEXT PRIMARY KEY, value TEXT NOT NULL);
"""

DETECTIONS = """
query SiteDetections($after: String) {
  detections(period: {count: %d, unit: "day"}, %s, first: %d, after: $after) {
    pageInfo { hasNextPage endCursor }
    nodes { id timestamp confidence species { scientificName commonName } soundscape { url } }
  }
}
"""

ABOUT = """
query SiteSpecies($sci: String!) {
  species(scientificName: $sci) { wikipediaSummary wikipediaUrl ebirdUrl }
}
"""


def slug(sci):
    return re.sub(r"[^a-z0-9]+", "-", sci.lower()).strip("-")


def brief(text, limit=520):
    """The opening sentences of a Wikipedia summary, cut at a sentence end."""
    text = re.sub(r"\s+", " ", re.sub(r"(?<=[a-z\])]\.)(?=[A-Z])", " ", text)).strip()
    kept = ""
    for sentence in re.split(r"(?<=[.!?]) (?=[A-Z])", text):
        if kept and len(kept) + len(sentence) > limit:
            break
        kept = f"{kept} {sentence}".strip()
    return kept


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


class Site:
    def __init__(self, log):
        self.log = log
        self.wake = threading.Event()
        self.media_cache = OrderedDict()
        self.media_lock = threading.Lock()
        self.status = "starting"
        self.pruned_on = None
        self.name = "Avian Visitors"
        self._art = None
        self._db().close()

    # ---- detections ------------------------------------------------------------

    def _db(self):
        os.makedirs(os.path.dirname(DB), exist_ok=True)
        db = sqlite3.connect(DB, timeout=30)
        db.row_factory = sqlite3.Row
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
            query = DETECTIONS % (days, where, PAGE)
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
                    # Times are kept as the station's own wall clock.
                    rows.append((int(node["id"]), stamp.strftime("%Y-%m-%d"), stamp.strftime("%H:%M:%S"), sci,
                                 species.get("commonName") or sci, node.get("confidence"),
                                 url[len(MEDIA):] if url.startswith(MEDIA) else ""))
                with db:
                    cursor = db.executemany("INSERT OR IGNORE INTO detections VALUES(?, ?, ?, ?, ?, ?, ?)", rows)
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
        finally:
            db.close()

    def _prune(self, db):
        today = time.strftime("%Y-%m-%d")
        if self.pruned_on == today:
            return
        self.pruned_on = today
        cutoff = (datetime.now() - timedelta(days=RETAIN_DAYS)).strftime("%Y-%m-%d")
        with db:
            # SQLite returns the id of the row that holds the MIN / MAX.
            db.execute(
                "DELETE FROM detections WHERE day < ? "
                "AND id NOT IN (SELECT id FROM (SELECT id, MIN(day||' '||time) FROM detections GROUP BY sci)) "
                "AND id NOT IN (SELECT id FROM (SELECT id, MAX(confidence) FROM detections GROUP BY sci))",
                (cutoff,))

    def loop(self, config, seconds):
        while True:
            self.wake.clear()
            try:
                self.ingest(config())
            except Exception as e:
                self.status = f"BirdWeather read failed: {type(e).__name__}: {e}"
                self.log("site:", self.status)
            self.wake.wait(seconds)

    # ---- the API ----------------------------------------------------------------

    def _now(self, db):
        """The station's wall clock: the zone of its latest detection."""
        newest = self._get(db, "newest")
        zone = datetime.fromisoformat(newest).tzinfo if newest else None
        return datetime.now(zone).replace(tzinfo=None)

    def art(self):
        if self._art is None:
            try:
                self._art = {name[:-4] for name in os.listdir(ART) if name.endswith(".png")}
            except OSError:
                self._art = set()
        return self._art

    def _bird(self, row):
        base = slug(row["sci"])
        return dict(row, art=base in self.art(), flight=base + "-2" in self.art(), slug=base)

    def api(self, name, query):
        """One read-only endpoint. Returns a JSON-able object, or None for 404."""
        handler = {"birds": self.birds, "summary": self.summary, "lifelist": self.lifelist,
                   "bird": self.bird}.get(name)
        if handler is None:
            return None
        db = self._db()
        try:
            return handler(db, query)
        finally:
            db.close()

    def birds(self, db, query):
        """Who was heard in a window, loudest first: what the collage draws."""
        try:
            hours = int(query.get("hours", ["24"])[0])
        except ValueError:
            hours = 24
        hours = hours if hours in WINDOWS else 24
        now = self._now(db)
        since = (now - timedelta(hours=hours)).strftime(STAMP) if hours else ""
        rows = db.execute(
            "SELECT sci, com, COUNT(*) AS n, MAX(confidence) AS best, MAX(day||' '||time) AS last "
            "FROM detections WHERE day||' '||time > ? AND day||' '||time <= ? "
            "GROUP BY sci ORDER BY n DESC, sci", (since, now.strftime(STAMP))).fetchall()
        return {"name": self.name, "hours": hours, "now": now.strftime(STAMP),
                "detections": sum(r["n"] for r in rows), "species": [self._bird(r) for r in rows]}

    def summary(self, db, query):
        now = self._now(db)
        through, today = now.strftime(STAMP), now.strftime("%Y-%m-%d")

        def count(since):
            row = db.execute("SELECT COUNT(*) AS detections, COUNT(DISTINCT sci) AS species FROM detections "
                             "WHERE day||' '||time > ? AND day||' '||time <= ?", (since, through)).fetchone()
            return dict(row)

        def back(**span):
            return (now - timedelta(**span)).strftime(STAMP)

        month = (now - timedelta(days=29)).strftime("%Y-%m-%d")
        week = (now - timedelta(days=7)).strftime("%Y-%m-%d")
        by_hour = [0] * 24
        for row in db.execute("SELECT CAST(substr(time, 1, 2) AS INT) AS hour, COUNT(*) AS n FROM detections "
                              "WHERE day = ? GROUP BY hour", (today,)):
            by_hour[row["hour"]] = row["n"]
        usual = [0.0] * 24
        for row in db.execute("SELECT CAST(substr(time, 1, 2) AS INT) AS hour, COUNT(*) AS n, "
                              "COUNT(DISTINCT day) AS days FROM detections WHERE day >= ? AND day < ? "
                              "GROUP BY hour", (week, today)):
            usual[row["hour"]] = round(row["n"] / 7, 2)
        return {
            "name": self.name, "now": through,
            "hour": count(back(hours=1)), "day": count(back(hours=24)), "week": count(back(days=7)),
            "all": count(""),
            "since": db.execute("SELECT MIN(day) FROM detections").fetchone()[0],
            "daily": [dict(r) for r in db.execute(
                "SELECT day, COUNT(*) AS detections, COUNT(DISTINCT sci) AS species FROM detections "
                "WHERE day >= ? AND day <= ? GROUP BY day ORDER BY day", (month, today))],
            "today_by_hour": by_hour, "usual_by_hour": usual, "this_hour": now.hour,
            "newest": [self._bird(r) for r in db.execute(
                "SELECT sci, com, MIN(day||' '||time) AS first, COUNT(*) AS n FROM detections "
                "GROUP BY sci ORDER BY first DESC LIMIT 6")],
        }

    def lifelist(self, db, query):
        rows = db.execute(
            "SELECT sci, com, MIN(day||' '||time) AS first, MAX(day||' '||time) AS last, COUNT(*) AS n, "
            "MAX(confidence) AS best FROM detections GROUP BY sci ORDER BY first, sci").fetchall()
        return {"name": self.name, "now": self._now(db).strftime(STAMP),
                "species": [dict(self._bird(r), number=i + 1) for i, r in enumerate(rows)]}

    def bird(self, db, query):
        sci = query.get("sci", [""])[0]
        row = db.execute(
            "SELECT sci, com, MIN(day||' '||time) AS first, MAX(day||' '||time) AS last, COUNT(*) AS n, "
            "MAX(confidence) AS best FROM detections WHERE sci = ?", (sci,)).fetchone()
        if not row or not row["n"]:
            return None
        by_hour = [0] * 24
        for hit in db.execute("SELECT CAST(substr(time, 1, 2) AS INT) AS hour, COUNT(*) AS n FROM detections "
                              "WHERE sci = ? GROUP BY hour", (sci,)):
            by_hour[hit["hour"]] = hit["n"]
        number = db.execute(
            "SELECT COUNT(*) FROM (SELECT MIN(day||' '||time) AS first FROM detections GROUP BY sci) "
            "WHERE first <= ?", (row["first"],)).fetchone()[0]
        return dict(self._bird(row), number=number, now=self._now(db).strftime(STAMP), by_hour=by_hour,
                    about=self._about(db, sci),
                    recordings=[dict(r) for r in db.execute(
                        "SELECT id, day, MIN(time) AS time, MAX(confidence) AS confidence, file "
                        "FROM detections WHERE sci = ? AND file != '' GROUP BY file "
                        "ORDER BY day DESC, time DESC LIMIT 60", (sci,))])

    def _about(self, db, sci):
        """BirdWeather's Wikipedia summary for a species, kept for a month."""
        hit = db.execute("SELECT body, fetched FROM about WHERE sci = ?", (sci,)).fetchone()
        if hit and time.time() - hit["fetched"] < 30 * 86400:
            return json.loads(hit["body"])
        try:
            found = birdweather._graphql(ABOUT, 15, {"sci": sci}, strict=True)["data"].get("species") or {}
        except Exception:
            return json.loads(hit["body"]) if hit else {}
        about = {"text": brief(found.get("wikipediaSummary") or ""), "wikipedia": found.get("wikipediaUrl") or "",
                 "ebird": found.get("ebirdUrl") or ""}
        with db:
            db.execute("INSERT OR REPLACE INTO about VALUES(?, ?, ?)", (sci, json.dumps(about), int(time.time())))
        return about

    # ---- recordings and files ------------------------------------------------------

    def recording(self, query):
        """A detection's BirdWeather soundscape, or with ?sci= that species'
        most confident one. Relayed, so the page can also read the samples
        and draw a spectrogram. Returns (content_type, bytes) or None."""
        name = query.get("file", [""])[0]
        sci = query.get("sci", [""])[0]
        if not name and sci:
            db = self._db()
            try:
                row = db.execute("SELECT file FROM detections WHERE sci = ? AND file != '' "
                                 "ORDER BY confidence DESC, day DESC, time DESC LIMIT 1", (sci,)).fetchone()
            finally:
                db.close()
            name = row["file"] if row else ""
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
    def stamp_filters():
        """The SVG filter definitions upstream's stamp designs refer to; they
        live in its index.html."""
        try:
            with open(os.path.join(UPSTREAM, "index.html"), encoding="utf-8") as f:
                found = re.search(r'<svg[^>]*id="stampFilters".*?</svg>', f.read(), re.S)
        except OSError:
            found = None
        return ("image/svg+xml", (found.group(0) if found else "<svg></svg>").encode())

    @staticmethod
    def art_small(name, width):
        """An illustration scaled down for the collage: the originals are
        about 400 KB each, and a page shows dozens."""
        if not re.fullmatch(r"[a-z0-9-]+\.png", name) or width not in ART_WIDTHS:
            return None
        source = os.path.join(ART, name)
        cached = os.path.join(os.path.dirname(DB), "art", f"{width}-{name[:-4]}.webp")
        try:
            if not os.path.exists(cached) or os.path.getmtime(cached) < os.path.getmtime(source):
                from PIL import Image
                os.makedirs(os.path.dirname(cached), exist_ok=True)
                with Image.open(source) as image:
                    image.thumbnail((width, width * 2))
                    image.save(cached + ".tmp", "WEBP", quality=84, method=4)
                os.replace(cached + ".tmp", cached)
            with open(cached, "rb") as f:
                return "image/webp", f.read()
        except OSError:
            return None

    @staticmethod
    def file(path):
        """A static file: the built frontend, or upstream's artwork and stamp
        files under their own prefixes. Returns (content_type, bytes) or None."""
        # Upstream's stamp sheets ask for their textures at both of these.
        for prefix, base in (("/art/", ART), ("/upstream/", UPSTREAM), ("/avian/assets/", ASSETS),
                             ("/assets/stamp/", os.path.join(UPSTREAM, "assets", "stamp"))):
            if path.startswith(prefix):
                relative = path[len(prefix):]
                break
        else:
            base, relative = SITE, path.lstrip("/") or "index.html"
        full = os.path.realpath(os.path.join(base, relative))
        if not full.startswith(os.path.realpath(base) + os.sep) or not os.path.isfile(full):
            return None
        with open(full, "rb") as f:
            return mimetypes.guess_type(full)[0] or "application/octet-stream", f.read()
