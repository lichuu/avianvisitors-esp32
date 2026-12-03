"""The website: upstream's frontend, unmodified, with its API answered here.

Upstream's site is a static frontend plus PHP endpoints that query a
BirdNET-Pi's detections. There is no BirdNET-Pi here, so this module keeps
its own SQLite table of detections, filled from BirdWeather's public API for
the station or ZIP area the frame draws, and returns the same JSON those
endpoints do. Everything it serves is read-only, and nothing under upstream's
admin menu is implemented.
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
import clean

ROOT = os.environ.get("AVIAN_ROOT", "/opt/AvianVisitors")
FRONTEND = os.path.join(ROOT, "avian", "frontend")
ASSETS = os.path.join(ROOT, "avian", "assets")
ART = os.path.join(ASSETS, "illustrations")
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
QUIET_PEAK = 0.25        # clips peaking below this are boosted
# How hard to filter noise out of boosted clips: gentle, medium, strong, or off.
DENOISE = os.environ.get("SITE_DENOISE", "medium")
MAX_GAIN = 4000
ACTIONS = frozenset("_" + name for name in (
    "stats", "lifelist", "recent", "species", "timeseries", "firstseen", "calendar", "rhythm", "hourly"))
# The site has no station owner signed in, so the admin menu has nothing to show.
OVERLAY = os.path.join(os.path.dirname(os.path.abspath(__file__)), "overlay.html")
HIDE_ADMIN = b"<style>#menuShell{display:none!important}</style></head>"
STAMP = "%Y-%m-%d %H:%M:%S"

# Nothing BirdWeather calls a thing leaves this server: its detection IDs and
# clip paths name the station, and the station has an address. Pages get the
# local `id` instead, and ask for a clip as "<id>.flac".
SCHEMA_VERSION = 2
SCHEMA = """
CREATE TABLE IF NOT EXISTS detections (
  id INTEGER PRIMARY KEY AUTOINCREMENT, bw INTEGER NOT NULL UNIQUE, day TEXT NOT NULL, time TEXT NOT NULL,
  sci TEXT NOT NULL, com TEXT NOT NULL, confidence REAL, clip TEXT NOT NULL);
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


APPEARANCE = re.compile(r"\b(plumage|colou?r\w*|crest\w*|bill|beak|wings?|tail|breast|underparts|"
                        r"streak\w*|strip\w+|patch\w*|markings?|crown|throat|feathers?)\b", re.I)


def field_guide(summary, url):
    """A Wikipedia summary laid out as upstream's postcard expects: an opening
    paragraph, a second one, and one sentence on what the bird looks like."""
    text = re.sub(r"\s+", " ", re.sub(r"(?<=[a-z\])]\.)(?=[A-Z])", " ", summary)).strip()
    sentences = re.split(r"(?<=[.!?]) (?=[A-Z])", text) if text else []
    marks = next((s for s in sentences[2:] if APPEARANCE.search(s) and len(s) < 260), None)
    rest = [s for s in sentences if s is not marks]
    first, second, room = rest[:2], [], 330
    for sentence in rest[2:]:
        if len(sentence) > room:
            break
        second.append(sentence)
        room -= len(sentence)
    wikipedia = url if url.startswith("https://en.wikipedia.org/wiki/") else None
    return {
        "extract": text, "paragraphs": [" ".join(p) for p in (first, second) if p], "distinctive": marks,
        "thumbnail": None, "title": wikipedia and wikipedia.rsplit("/", 1)[1].replace("_", " "),
        "source": wikipedia and {"name": "Wikipedia", "url": wikipedia, "license": "CC BY-SA 4.0"},
    }


def audible(kind, body):
    """Some stations upload clips recorded very quietly (peaks near -66 dB),
    which play as silence. Scale a clip so its peak sits at a normal level,
    and take out the hiss and rumble that scaling it up brings with it."""
    try:
        import io

        import numpy
        import soundfile
        samples, rate = soundfile.read(io.BytesIO(body), dtype="float32", always_2d=True)
        peak = float(numpy.abs(samples).max()) if samples.size else 0.0
        if not 0 < peak < QUIET_PEAK:
            return kind, body
        samples = samples.mean(axis=1) * min(MAX_GAIN, 0.7 / peak)
        if DENOISE in clean.STRENGTHS:
            cleaned = clean.denoise(samples, rate, DENOISE)
            level = float(numpy.abs(cleaned).max())
            if level > 0:
                samples = cleaned * (0.7 / level)
        out = io.BytesIO()
        soundfile.write(out, samples, rate, format="FLAC", subtype="PCM_16")
        return "audio/flac", out.getvalue()
    except Exception:
        return kind, body  # an unreadable clip is still better relayed as it came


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
        if db.execute("PRAGMA user_version").fetchone()[0] != SCHEMA_VERSION:
            # An older layout: start over and read BirdWeather again.
            db.executescript("DROP TABLE IF EXISTS detections; DROP TABLE IF EXISTS bw_ingest; "
                             f"PRAGMA user_version = {SCHEMA_VERSION};")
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
                    cursor = db.executemany(
                        "INSERT OR IGNORE INTO detections(bw, day, time, sci, com, confidence, clip) "
                        "VALUES(?, ?, ?, ?, ?, ?, ?)", rows)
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

    # ---- upstream's API, answered from our table ---------------------------------
    #
    # The frontend is upstream's, unmodified, so these return the JSON its PHP
    # endpoints return (avian/api/birdnet-api.php and wiki.php), from the same
    # queries written for this table.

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

    def api(self, name, query):
        """One read-only endpoint. Returns (status, JSON-able body), or None for 404."""
        db = self._db()
        try:
            if name == "wiki.php":
                return 200, self._wiki(db, query.get("sci", [""])[0])
            if name != "birdnet-api.php":
                return None
            action = getattr(self, "_" + query.get("action", ["stats"])[0], None)
            if action is None or action.__name__ not in ACTIONS:
                return 404, {"error": "unknown action"}
            now = self._now(db)
            today, day = now.strftime("%Y-%m-%d"), query.get("date", [None])[0]
            if day is not None and (not re.fullmatch(r"\d{4}-\d\d-\d\d", day) or day > today):
                return 400, {"error": "bad date"}
            day = day or today
            when = {"date": day, "today": today, "is_today": day == today, "now": now,
                    "anchor": now.strftime(STAMP) if day == today else day + " 23:59:59"}
            body = action(db, query, when)
            if "error" in body:
                return 400, body
            return 200, dict(body, educator_scope=None, as_of=datetime.now(timezone.utc).isoformat(timespec="seconds"))
        finally:
            db.close()

    @staticmethod
    def _number(query, name, default, low, high):
        try:
            return max(low, min(high, int(query.get(name, [default])[0])))
        except ValueError:
            return default

    @staticmethod
    def _since(anchor, hours):
        if hours >= 1000000:
            return ""
        return (datetime.strptime(anchor, STAMP) - timedelta(hours=hours)).strftime(STAMP)

    def _stats(self, db, query, when):
        anchor = when["anchor"]

        def tally(since, until=anchor):
            return db.execute("SELECT COUNT(*) AS detections, COUNT(DISTINCT sci) AS species FROM detections "
                              "WHERE day||' '||time > ? AND day||' '||time <= ?", (since, until)).fetchone()

        day = db.execute("SELECT COUNT(*) AS detections, COUNT(DISTINCT sci) AS species FROM detections "
                         "WHERE day = ?", (when["date"],)).fetchone()
        total, week = tally(""), tally(self._since(anchor, 168))
        return {
            "totals": dict(total), "today": dict(day),
            "last_hour": {"detections": tally(self._since(anchor, 1))["detections"]},
            "week": dict(week),
            "started": db.execute("SELECT MIN(day) FROM detections WHERE day||' '||time <= ?", (anchor,)).fetchone()[0],
            "date": when["date"], "station_date": when["today"], "is_today": when["is_today"], "anchor": anchor,
        }

    def _lifelist(self, db, query, when):
        return {"species": [dict(r) for r in db.execute(
            "SELECT sci, com, MIN(day||' '||time) AS first_seen, MAX(day||' '||time) AS last_seen, COUNT(*) AS n, "
            "MAX(confidence) AS best_conf FROM detections GROUP BY sci ORDER BY first_seen")]}

    def _recent(self, db, query, when):
        hours = self._number(query, "hours", 24, 1, 1000000)
        anchor, start = when["anchor"], self._since(when["anchor"], hours)
        rows = [dict(r) for r in db.execute(
            "SELECT sci, com, COUNT(*) AS n, MAX(confidence) AS best_conf, MAX(day||' '||time) AS last_seen "
            "FROM detections WHERE day||' '||time > ? AND day||' '||time <= ? "
            "GROUP BY sci ORDER BY last_seen DESC", (start, anchor))]
        for row in rows:
            best = db.execute(
                "SELECT id, clip, day, time FROM detections WHERE sci = ? AND day||' '||time > ? "
                "AND day||' '||time <= ? ORDER BY confidence DESC LIMIT 1", (row["sci"], start, anchor)).fetchone()
            row.update(top_file=f"{best['id']}.flac" if best["clip"] else None, detection_id=best["id"],
                       top_at=f"{best['day']} {best['time']}")
        return {"hours": hours, "date": when["date"], "station_date": when["today"], "is_today": when["is_today"],
                "anchor": anchor, "reset_at_midnight": False, "midnight_clamped": False,
                "window_start": start or None, "species": rows, "site_name": self.name}

    def _species(self, db, query, when):
        sci = query.get("sci", [""])[0]
        if not sci:
            return {"error": "sci= required"}
        limit, offset = self._number(query, "limit", 500, 1, 1000), self._number(query, "offset", 0, 0, 10**9)
        found = [dict(r) for r in db.execute(
            "SELECT id AS detection_id, day AS d, time AS t, "
            "CASE WHEN clip = '' THEN '' ELSE id || '.flac' END AS file, confidence AS conf FROM detections "
            "WHERE sci = ? ORDER BY day DESC, time DESC LIMIT ? OFFSET ?", (sci, limit, offset))]
        summary = db.execute(
            "SELECT com, COUNT(*) AS total, MIN(day||' '||time) AS first_seen, MAX(day||' '||time) AS last_seen, "
            "MAX(confidence) AS best_conf FROM detections WHERE sci = ?", (sci,)).fetchone()
        return {"sci": sci, "summary": dict(summary), "detections": found,
                "page": {"limit": limit, "offset": offset, "returned": len(found)}}

    def _timeseries(self, db, query, when):
        days, today = self._number(query, "days", 30, 1, 90), when["today"]

        def back(count):
            return (when["now"] - timedelta(days=count)).strftime("%Y-%m-%d")

        return {
            "days": days,
            "daily": [dict(r) for r in db.execute(
                "SELECT day AS date, COUNT(*) AS detections, COUNT(DISTINCT sci) AS species FROM detections "
                "WHERE day >= ? AND day <= ? GROUP BY day ORDER BY day", (back(days - 1), today))],
            "by_hour": [dict(r) for r in db.execute(
                "SELECT CAST(substr(time, 1, 2) AS INT) AS hour, COUNT(*) AS detections FROM detections "
                "WHERE day >= ? AND day <= ? GROUP BY hour ORDER BY hour", (back(30), today))],
        }

    def _firstseen(self, db, query, when):
        return {"date": when["date"], "station_date": when["today"], "is_today": when["is_today"],
                "species": [dict(r) for r in db.execute(
                    "SELECT sci, com, MIN(day||' '||time) AS first_seen, COUNT(*) AS total FROM detections "
                    "WHERE day||' '||time <= ? GROUP BY sci ORDER BY first_seen DESC LIMIT ?",
                    (when["anchor"], self._number(query, "limit", 10, 1, 50)))]}

    def _calendar(self, db, query, when):
        days = [dict(r) for r in db.execute(
            "SELECT day AS date, COUNT(*) AS detections, COUNT(DISTINCT sci) AS species FROM detections "
            "WHERE day <= ? GROUP BY day ORDER BY day", (when["today"],))]
        return {"station_date": when["today"], "first_date": days[0]["date"] if days else None,
                "last_date": days[-1]["date"] if days else None, "days": days}

    def _rhythm(self, db, query, when):
        days, hours = self._number(query, "days", 7, 1, 30), self._number(query, "hours", 24, 1, 1000000)
        anchor, day = when["anchor"], when["date"]
        slot = "(CAST(substr(time, 1, 2) AS INT) * 60 + CAST(substr(time, 4, 2) AS INT))"
        mode = "week" if hours == 168 else "all-day" if hours >= 1000000 else "day"
        if mode == "week":
            def week(since, until, name):
                return [dict(r) for r in db.execute(
                    f"SELECT {slot} AS slot, ROUND(COUNT(*) * 1.0 / 7, 2) AS {name} FROM detections "
                    "WHERE day||' '||time > ? AND day||' '||time <= ? GROUP BY slot ORDER BY slot", (since, until))]
            today = week(self._since(anchor, 168), anchor, "detections")
            usual = week(self._since(anchor, 336), self._since(anchor, 168), "avg")
        else:
            today = [dict(r) for r in db.execute(
                f"SELECT {slot} AS slot, COUNT(*) AS detections FROM detections WHERE day = ? "
                "GROUP BY slot ORDER BY slot", (day,))]
            first = (datetime.strptime(day, "%Y-%m-%d") - timedelta(days=days)).strftime("%Y-%m-%d")
            usual = [dict(r) for r in db.execute(
                f"SELECT {slot} AS slot, ROUND(COUNT(*) * 1.0 / {days}, 2) AS avg FROM detections "
                "WHERE day >= ? AND day < ? GROUP BY slot ORDER BY slot", (first, day))]
        now = when["now"]
        now_slot = now.hour * 60 + now.minute if when["is_today"] and mode != "week" else 1439
        return {"days": days, "hours": hours, "mode": mode, "date": day, "station_date": when["today"],
                "is_today": when["is_today"], "slots": 1440, "today": today, "avg": usual,
                "now_slot": now_slot, "now_hour": now_slot // 60,
                "range_start_slot": max(0, now_slot - 59) if hours <= 1 else max(0, now_slot - 719) if hours <= 12 else 0,
                "range_end_slot": now_slot if hours <= 12 else 1439}

    def _hourly(self, db, query, when):
        day = when["date"]
        species = {}
        for row in db.execute(
                "WITH top AS (SELECT sci FROM detections WHERE day = ? GROUP BY sci "
                "             ORDER BY COUNT(*) DESC, sci LIMIT ?) "
                "SELECT d.sci, d.com, CAST(substr(d.time, 1, 2) AS INT) AS hour, COUNT(*) AS n "
                "FROM detections d JOIN top ON top.sci = d.sci WHERE d.day = ? GROUP BY d.sci, hour",
                (day, self._number(query, "limit", 15, 1, 30), day)):
            entry = species.setdefault(row["sci"], {"sci": row["sci"], "com": row["com"], "total": 0, "hours": []})
            entry["hours"].append({"hour": row["hour"], "n": row["n"]})
            entry["total"] += row["n"]
        return {"date": day, "station_date": when["today"], "is_today": when["is_today"],
                "anchor_hour": when["now"].hour if when["is_today"] else 23,
                "species": sorted(species.values(), key=lambda s: (-s["total"], s["sci"]))}

    def _wiki(self, db, sci):
        """What wiki.php returns, from BirdWeather's copy of the Wikipedia
        summary (kept for a month) instead of Wikipedia itself."""
        hit = db.execute("SELECT body, fetched FROM about WHERE sci = ?", (sci,)).fetchone()
        if hit and time.time() - hit["fetched"] < 30 * 86400:
            return json.loads(hit["body"])
        try:
            found = birdweather._graphql(ABOUT, 15, {"sci": sci}, strict=True)["data"].get("species") or {}
        except Exception:
            return json.loads(hit["body"]) if hit else field_guide("", "")
        body = field_guide(found.get("wikipediaSummary") or "", found.get("wikipediaUrl") or "")
        with db:
            db.execute("INSERT OR REPLACE INTO about VALUES(?, ?, ?)", (sci, json.dumps(body), int(time.time())))
        return body

    def cutout(self, query):
        """A bird's illustration, as cutout.php serves it: ?sci= and ?pose=2 for flight."""
        base = slug(query.get("sci", [""])[0])
        flight = query.get("pose", ["1"])[0] == "2" and base + "-2" in self.art()
        if base not in self.art():
            return None
        with open(os.path.join(ART, base + ("-2" if flight else "") + ".png"), "rb") as f:
            return "image/png", f.read()

    # ---- recordings and files ------------------------------------------------------

    def recording(self, query):
        """What recording.php serves: a detection's clip by ?file=, or with
        ?sci= that species' clip (the ?detection= given, else its most
        confident). Relayed from BirdWeather and brought up to a normal level.
        Returns (content_type, bytes) or None."""
        asked = re.fullmatch(r"([0-9]{1,15})\.flac", query.get("file", [""])[0])
        sci = query.get("sci", [""])[0]
        detection = query.get("detection", [""])[0]
        db = self._db()
        try:
            if asked:
                row = db.execute("SELECT clip FROM detections WHERE id = ?", (int(asked.group(1)),)).fetchone()
            elif sci:
                row = db.execute(
                    "SELECT clip FROM detections WHERE sci = ? AND clip != '' "
                    "ORDER BY id = ? DESC, confidence DESC, day DESC, time DESC LIMIT 1",
                    (sci, int(detection) if detection.isdigit() else -1)).fetchone()
            else:
                row = None
        finally:
            db.close()
        name = row["clip"] if row else ""
        if not re.fullmatch(r"soundscapes/[0-9]+/[A-Za-z0-9_.-]+\.(flac|mp3|wav|m4a|ogg)", name):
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
        kind, body = audible(kind if kind.startswith("audio/") else "audio/flac", body)
        with self.media_lock:
            self.media_cache[name] = (kind, body)
            while len(self.media_cache) > 12:
                self.media_cache.popitem(last=False)
        return kind, body

    @staticmethod
    def file(path):
        """A file of upstream's frontend, or of its artwork under /avian/assets/.
        Returns (content_type, bytes) or None."""
        base, relative = FRONTEND, path.lstrip("/") or "index.html"
        if relative.startswith("avian/assets/"):
            base, relative = ASSETS, relative[len("avian/assets/"):]
        elif relative in ("favicon.png", "favicon.ico"):
            # The page links ./favicon.png; upstream keeps the icon with its artwork.
            base, relative = ASSETS, "favicon.png"
        full = os.path.realpath(os.path.join(base, relative))
        if not full.startswith(os.path.realpath(base) + os.sep) or not os.path.isfile(full):
            return None
        with open(full, "rb") as f:
            body = f.read()
        if base is FRONTEND and relative == "index.html":
            with open(OVERLAY, "rb") as f:
                body = body.replace(b"</head>", HIDE_ADMIN, 1).replace(b"</body>", f.read() + b"</body>", 1)
        return mimetypes.guess_type(full)[0] or "application/octet-stream", body
