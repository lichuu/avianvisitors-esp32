"""python -m unittest test_reports"""
import json
import os
import tempfile
import unittest

import reports


class ReportsTest(unittest.TestCase):
    def setUp(self):
        self.store = reports.Reports(os.path.join(tempfile.mkdtemp(), "reports.db"))

    def post(self, now=1000, **fields):
        body = {"device": "0123456789ab", "event": "wake"}
        body.update(fields)
        return self.store.add(json.dumps(body).encode(), now=now)

    def test_keeps_only_known_fields(self):
        self.post(battery_mv=3935, battery_pct=71, usb=False, charging=True, outcome="no change; skip",
                  ssid="home", password="hunter2", station=12345, lat=42.1, zip="00000")
        frame = self.store.listing()["frames"][0]
        report = frame["reports"][0]
        self.assertEqual(frame["device"], "0123456789ab")
        self.assertEqual(report, {"event": "wake", "battery_mv": 3935, "battery_pct": 71, "usb": False, "charging": True,
                                  "outcome": "no change; skip", "at": 1000})

    def test_wrong_types_are_dropped_and_text_is_cut(self):
        self.post(battery_mv="3935", usb=1, rssi=True, outcome="x" * 1000)
        report = self.store.listing()["frames"][0]["reports"][0]
        self.assertNotIn("battery_mv", report)
        self.assertNotIn("usb", report)
        self.assertNotIn("rssi", report)
        self.assertEqual(len(report["outcome"]), reports.TEXT_LIMIT)

    def test_bad_reports_are_refused(self):
        for raw in (b"not json", b"[]", json.dumps({"event": "wake"}).encode(),
                    json.dumps({"device": "01:23:45:67:89:AB", "event": "wake"}).encode(),
                    json.dumps({"device": "0123456789ab"}).encode()):
            with self.assertRaises(ValueError):
                self.store.add(raw)

    def test_a_wish_is_handed_over_until_the_frame_has_it(self):
        self.assertEqual(self.post(), {"ok": True})
        self.assertEqual(self.store.ask({"size": 110}), {"device": "0123456789ab", "waiting": {"size": 110}})
        self.assertEqual(self.store.ask({"names": False})["waiting"], {"size": 110, "names": False})
        answer = self.post(size=100)
        self.assertEqual(answer["settings"], {"size": 110, "names": False})
        self.assertEqual(self.post(size=100, wish=answer["wish"] - 1)["wish"], answer["wish"])
        self.assertEqual(self.store.listing()["frames"][0]["waiting"], {"size": 110, "names": False})
        self.assertEqual(self.post(size=110, wish=answer["wish"]), {"ok": True})
        self.assertIsNone(self.store.listing()["frames"][0]["waiting"])
        self.store.ask({"size": 90})
        self.assertGreater(self.post(size=110, wish=answer["wish"])["wish"], answer["wish"])

    def test_a_wish_goes_to_its_own_frame(self):
        with self.assertRaises(ValueError):
            self.store.ask({"size": 110})  # no frame yet
        self.post()
        self.post(device="000000000001")
        with self.assertRaises(ValueError):
            self.store.ask({"size": 110})  # which one?
        self.store.ask({"device": "000000000001", "size": 110})
        self.assertEqual(self.post(), {"ok": True})
        self.assertEqual(self.post(device="000000000001")["settings"], {"size": 110})

    def test_bad_wishes_are_refused(self):
        self.post()
        for asked in ([], {}, {"size": 300}, {"size": True}, {"size": "110"}, {"names": 1}, {"mat": [1, 2, 3]},
                      {"mat": [50, 60, 20, 140]}, {"reports": "http://example.com"}, {"ssid": "x"}, {"size": 100, "zip": "1"}):
            with self.assertRaises(ValueError, msg=str(asked)):
                self.store.ask(asked)
        self.store.ask({"mat": [17.5, 100.5, 21, 141]})
        self.store.ask({"mat": None})

    def test_newest_first_and_capped(self):
        real = reports.KEEP_PER_DEVICE
        reports.KEEP_PER_DEVICE = 3
        try:
            for i in range(5):
                self.post(now=1000 + i, awake_ms=i)
        finally:
            reports.KEEP_PER_DEVICE = real
        frame = self.store.listing()["frames"][0]
        self.assertEqual(frame["count"], 3)
        self.assertEqual([r["awake_ms"] for r in frame["reports"]], [4, 3, 2])

    def test_number_of_frames_is_capped(self):
        real = reports.MAX_DEVICES
        reports.MAX_DEVICES = 2
        try:
            self.post(device="000000000001")
            self.post(device="000000000002")
            self.post(device="000000000001")  # a known frame still gets in
            self.post(device="000000000003")  # a new one replaces the frame silent longest
        finally:
            reports.MAX_DEVICES = real
        self.assertEqual([f["device"] for f in self.store.listing()["frames"]], ["000000000003", "000000000001"])


if __name__ == "__main__":
    unittest.main()
