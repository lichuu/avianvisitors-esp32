"""python -m unittest test_website  (needs upstream's frame/ on AVIAN_FRAME_DIR, soundfile and numpy)"""
import os
import sys
import tempfile
import unittest
from datetime import datetime, timedelta, timezone

_data = tempfile.mkdtemp()
os.environ["BIRDFRAME_DATA"] = _data
sys.path.insert(0, os.environ.get("AVIAN_FRAME_DIR", "/opt/AvianVisitors/frame"))

import website  # noqa: E402

ZONE = timezone(timedelta(hours=-5))
STATION = 98765   # stands in for a BirdWeather station ID, which must never be served


class WebsiteTest(unittest.TestCase):
    def setUp(self):
        self.site = website.Site(lambda *parts: None)
        self.site._art = {"cyanocitta-cristata", "cyanocitta-cristata-2", "corvus-brachyrhynchos"}
        self.now = datetime.now(ZONE).replace(microsecond=0)
        db = self.site._db()
        with db:
            db.execute("DELETE FROM detections")
            db.execute("DELETE FROM sqlite_sequence WHERE name = 'detections'")
            db.execute("DELETE FROM about")
            self.site._put(db, "area", f"stationIds: [{STATION}]")
            self.site._put(db, "newest", self.now.isoformat())
            rows = [
                (STATION * 1000 + 1, -10, "Cyanocitta cristata", "Blue Jay", 0.9, f"soundscapes/{STATION}/{STATION}-a.flac"),
                (STATION * 1000 + 2, -20, "Cyanocitta cristata", "Blue Jay", 0.7, f"soundscapes/{STATION}/{STATION}-a.flac"),
                (STATION * 1000 + 3, -30, "Corvus brachyrhynchos", "American Crow", 0.8, f"soundscapes/{STATION}/{STATION}-b.flac"),
                (STATION * 1000 + 4, -60 * 30, "Cygnus columbianus", "Tundra Swan", 0.6, ""),
            ]
            for ident, minutes, sci, com, confidence, file in rows:
                at = self.now + timedelta(minutes=minutes)
                db.execute("INSERT INTO detections(bw, day, time, sci, com, confidence, clip) "
                           "VALUES(?, ?, ?, ?, ?, ?, ?)",
                           (ident, at.strftime("%Y-%m-%d"), at.strftime("%H:%M:%S"), sci, com, confidence, file))
            db.execute("INSERT INTO about VALUES(?, ?, ?)",
                       ("Cyanocitta cristata", '{"paragraphs": ["A jay."]}', int(self.now.timestamp())))
        db.close()

    def ask(self, action, **query):
        status, body = self.site.api("birdnet-api.php", dict({"action": [action]}, **{k: [str(v)] for k, v in query.items()}))
        self.assertEqual(status, 200, body)
        return body

    def test_recent_matches_upstream_shape(self):
        hour = self.ask("recent", hours=1)
        self.assertEqual([(b["com"], b["n"]) for b in hour["species"]], [("Blue Jay", 2), ("American Crow", 1)])
        jay = hour["species"][0]
        self.assertEqual((jay["top_file"], jay["detection_id"], jay["best_conf"]), ("1.flac", 1, 0.9))
        self.assertEqual(set(hour) >= {"hours", "date", "anchor", "window_start", "site_name", "educator_scope", "as_of"}, True)
        self.assertEqual(len(self.ask("recent", hours=168)["species"]), 3)
        self.assertIsNone(self.ask("recent", hours=1000000)["window_start"])

    def test_stats(self):
        stats = self.ask("stats")
        self.assertEqual(stats["totals"], {"detections": 4, "species": 3})
        self.assertEqual(stats["last_hour"], {"detections": 3})
        self.assertTrue(stats["is_today"])

    def test_life_list_and_first_seen(self):
        self.assertEqual([b["com"] for b in self.ask("lifelist")["species"]], ["Tundra Swan", "American Crow", "Blue Jay"])
        newest = self.ask("firstseen", limit=2)["species"]
        self.assertEqual([(b["com"], b["total"]) for b in newest], [("Blue Jay", 2), ("American Crow", 1)])

    def test_species(self):
        page = self.ask("species", sci="Cyanocitta cristata", limit=1)
        self.assertEqual(page["summary"]["total"], 2)
        self.assertEqual(page["page"], {"limit": 1, "offset": 0, "returned": 1})
        self.assertEqual(set(page["detections"][0]), {"detection_id", "d", "t", "file", "conf"})

    def test_charts(self):
        self.assertEqual(sum(d["detections"] for d in self.ask("calendar")["days"]), 4)
        self.assertEqual(sum(d["detections"] for d in self.ask("timeseries", days=7)["daily"]), 4)
        rhythm = self.ask("rhythm", hours=24)
        self.assertEqual((rhythm["mode"], rhythm["slots"]), ("day", 1440))
        self.assertEqual(self.ask("rhythm", hours=168)["mode"], "week")
        hourly = self.ask("hourly")
        self.assertEqual(sum(s["total"] for s in hourly["species"]), self.ask("stats")["today"]["detections"])

    def test_nothing_served_names_the_station(self):
        import json
        answers = [self.ask(action, **query) for action, query in (
            ("stats", {}), ("lifelist", {}), ("recent", {"hours": 1000000}), ("timeseries", {}), ("firstseen", {}),
            ("calendar", {}), ("rhythm", {}), ("hourly", {}), ("species", {"sci": "Cyanocitta cristata"}),
            ("species", {"sci": "Cygnus columbianus"}))]
        self.assertNotIn(str(STATION), json.dumps(answers))
        swan = answers[-1]["detections"][0]
        self.assertEqual(swan["file"], "")  # no clip, so nothing to ask for

    def test_bad_requests(self):
        self.assertEqual(self.site.api("birdnet-api.php", {"action": ["db"]})[0], 404)
        self.assertEqual(self.site.api("birdnet-api.php", {"action": ["_db"]})[0], 404)
        self.assertEqual(self.site.api("birdnet-api.php", {"action": ["stats"], "date": ["2999-01-01"]})[0], 400)
        self.assertEqual(self.site.api("birdnet-api.php", {"action": ["species"]})[0], 400)
        for name in ("config.php", "menu.php", "export.php", "generate.php"):
            self.assertIsNone(self.site.api(name, {}))

    def test_wiki_and_cutout(self):
        status, about = self.site.api("wiki.php", {"sci": ["Cyanocitta cristata"]})
        self.assertEqual((status, about["paragraphs"]), (200, ["A jay."]))
        self.assertIsNone(self.site.cutout({"sci": ["Cygnus columbianus"]}))
        self.assertIsNone(self.site.cutout({"sci": ["../../etc/passwd"]}))

    def test_recording_names_are_checked(self):
        for name in ("../../etc/passwd", f"soundscapes/{STATION}/{STATION}-a.flac", "http://example.com/a.flac",
                     "4.flac", "999.flac", ""):
            self.assertIsNone(self.site.recording({"file": [name]}))

    def test_files_stay_inside_their_folders(self):
        for path in ("/../../frame/display.py", "/avian/assets/../../../etc/passwd", "/../app.py"):
            self.assertIsNone(website.Site.file(path))

    def test_favicon_comes_from_upstreams_artwork(self):
        seen = []
        real, website.ASSETS = website.ASSETS, tempfile.mkdtemp()
        try:
            with open(os.path.join(website.ASSETS, "favicon.png"), "wb") as f:
                f.write(b"\x89PNG icon")
            for path in ("/favicon.png", "/favicon.ico"):
                seen.append(website.Site.file(path))
        finally:
            website.ASSETS = real
        self.assertEqual(seen, [("image/png", b"\x89PNG icon")] * 2)

    def test_field_guide(self):
        text = ("The blue jay is a passerine bird.It lives in forests. It breeds in both kinds of forest. "
                "Its coloration is predominantly blue, with a white chest. " + "It eats many things. " * 40)
        card = website.field_guide(text, "https://en.wikipedia.org/wiki/Blue_jay")
        self.assertEqual(card["paragraphs"][0], "The blue jay is a passerine bird. It lives in forests.")
        self.assertEqual(card["distinctive"], "Its coloration is predominantly blue, with a white chest.")
        self.assertNotIn(card["distinctive"], " ".join(card["paragraphs"]))
        self.assertEqual((card["title"], card["source"]["url"]), ("Blue jay", "https://en.wikipedia.org/wiki/Blue_jay"))
        self.assertIsNone(website.field_guide("x", "https://evil.example/wiki/x")["source"])
        self.assertEqual(website.field_guide("", "")["paragraphs"], [])

    def test_quiet_clips_are_boosted(self):
        import io

        import numpy
        import soundfile
        tone = (numpy.sin(numpy.arange(4800) * 0.3) * 0.0005).astype("float32")
        quiet = io.BytesIO()
        soundfile.write(quiet, tone, 48000, format="FLAC", subtype="PCM_16")
        kind, body = website.audible("audio/flac", quiet.getvalue())
        louder, _ = soundfile.read(io.BytesIO(body), dtype="float32")
        self.assertAlmostEqual(float(numpy.abs(louder).max()), 0.7, delta=0.05)
        # Hiss under a call comes out lower once the clip is boosted and filtered.
        rng = numpy.random.default_rng(3)
        clip = (rng.standard_normal(48000) * 0.00004).astype("float32")
        clip[20000:26000] += (numpy.sin(numpy.arange(6000) * 0.5) * 0.0005).astype("float32")
        raw = io.BytesIO()
        soundfile.write(raw, clip, 48000, format="FLAC", subtype="PCM_24")
        cleaned, _ = soundfile.read(io.BytesIO(website.audible("audio/flac", raw.getvalue())[1]), dtype="float32")
        boosted = clip * (0.7 / float(numpy.abs(clip).max()))
        quiet = slice(2000, 16000)
        self.assertLess(float(numpy.abs(cleaned[quiet]).mean()), 0.4 * float(numpy.abs(boosted[quiet]).mean()))
        self.assertAlmostEqual(float(numpy.abs(cleaned).max()), 0.7, delta=0.05)
        normal = io.BytesIO()
        soundfile.write(normal, tone * 1000, 48000, format="FLAC", subtype="PCM_16")
        self.assertEqual(website.audible("audio/flac", normal.getvalue())[1], normal.getvalue())
        self.assertEqual(website.audible("audio/mpeg", b"not audio"), ("audio/mpeg", b"not audio"))


if __name__ == "__main__":
    unittest.main()
