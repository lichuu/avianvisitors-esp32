"""python -m unittest test_website  (needs upstream's frame/ on AVIAN_FRAME_DIR or ../../AvianVisitors)"""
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


class WebsiteTest(unittest.TestCase):
    def setUp(self):
        self.site = website.Site(lambda *parts: None)
        self.site._art = {"cyanocitta-cristata", "cyanocitta-cristata-2", "corvus-brachyrhynchos"}
        self.now = datetime.now(ZONE).replace(microsecond=0)
        db = self.site._db()
        with db:
            db.execute("DELETE FROM detections")
            db.execute("DELETE FROM about")
            self.site._put(db, "newest", self.now.isoformat())
            rows = [
                (1, -10, "Cyanocitta cristata", "Blue Jay", 0.9, "soundscapes/1/a.flac"),
                (2, -20, "Cyanocitta cristata", "Blue Jay", 0.7, "soundscapes/1/a.flac"),
                (3, -30, "Corvus brachyrhynchos", "American Crow", 0.8, "soundscapes/1/b.flac"),
                (4, -60 * 30, "Cygnus columbianus", "Tundra Swan", 0.6, ""),
            ]
            for ident, minutes, sci, com, confidence, file in rows:
                at = self.now + timedelta(minutes=minutes)
                db.execute("INSERT INTO detections VALUES(?, ?, ?, ?, ?, ?, ?)",
                           (ident, at.strftime("%Y-%m-%d"), at.strftime("%H:%M:%S"), sci, com, confidence, file))
            db.execute("INSERT INTO about VALUES(?, ?, ?)",
                       ("Cyanocitta cristata", '{"text": "A jay."}', int(self.now.timestamp())))
        db.close()

    def test_window_counts_and_order(self):
        hour = self.site.api("birds", {"hours": ["1"]})
        self.assertEqual([(b["com"], b["n"]) for b in hour["species"]], [("Blue Jay", 2), ("American Crow", 1)])
        self.assertEqual(hour["detections"], 3)
        self.assertEqual(len(self.site.api("birds", {"hours": ["168"]})["species"]), 3)
        self.assertEqual(self.site.api("birds", {"hours": ["7"]})["hours"], 24)  # not an offered window

    def test_art_flags(self):
        birds = {b["com"]: b for b in self.site.api("birds", {"hours": ["0"]})["species"]}
        self.assertTrue(birds["Blue Jay"]["art"] and birds["Blue Jay"]["flight"])
        self.assertTrue(birds["American Crow"]["art"] and not birds["American Crow"]["flight"])
        self.assertFalse(birds["Tundra Swan"]["art"])

    def test_life_list_is_numbered_by_arrival(self):
        listed = self.site.api("lifelist", {})["species"]
        self.assertEqual([(b["number"], b["com"]) for b in listed],
                         [(1, "Tundra Swan"), (2, "American Crow"), (3, "Blue Jay")])

    def test_bird_page(self):
        page = self.site.api("bird", {"sci": ["Cyanocitta cristata"]})
        self.assertEqual((page["n"], page["number"], page["about"]["text"]), (2, 3, "A jay."))
        self.assertEqual(sum(page["by_hour"]), 2)
        # Two detections in one clip are one recording, at its best confidence.
        self.assertEqual([(r["file"], r["confidence"]) for r in page["recordings"]], [("soundscapes/1/a.flac", 0.9)])
        self.assertIsNone(self.site.api("bird", {"sci": ["Nope nope"]}))

    def test_summary(self):
        summary = self.site.api("summary", {})
        self.assertEqual(summary["hour"], {"detections": 3, "species": 2})
        self.assertEqual(summary["all"], {"detections": 4, "species": 3})
        self.assertEqual(summary["newest"][0]["com"], "Blue Jay")
        self.assertEqual(len(summary["today_by_hour"]), 24)

    def test_unknown_endpoint(self):
        self.assertIsNone(self.site.api("config", {}))

    def test_recording_names_are_checked(self):
        for name in ("../../etc/passwd", "soundscapes/1/../../x.flac", "http://example.com/a.flac", ""):
            self.assertIsNone(self.site.recording({"file": [name]}))

    def test_files_stay_inside_their_folders(self):
        for path in ("/art/../../../etc/passwd", "/upstream/../../frame/display.py", "/../app.py"):
            self.assertIsNone(website.Site.file(path))
        self.assertIsNone(website.Site.art_small("../x.png", 320))
        self.assertIsNone(website.Site.art_small("cyanocitta-cristata.png", 9999))

    def test_brief_ends_on_a_sentence(self):
        text = "The blue jay is a bird.It lives in forests. " + "It eats many things. " * 40
        short = website.brief(text)
        self.assertTrue(short.startswith("The blue jay is a bird. It lives in forests."))
        self.assertTrue(short.endswith(".") and len(short) < 600)


if __name__ == "__main__":
    unittest.main()
