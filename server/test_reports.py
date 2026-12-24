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
        body = {"device": "7c0c5f50ec0c", "event": "wake"}
        body.update(fields)
        return self.store.add(json.dumps(body).encode(), now=now)

    def test_keeps_only_known_fields(self):
        self.post(battery_mv=3935, battery_pct=71, usb=False, charging=True, outcome="no change; skip",
                  ssid="home", password="hunter2", station=12345, lat=42.1, zip="00000")
        frame = self.store.listing()["frames"][0]
        report = frame["reports"][0]
        self.assertEqual(frame["device"], "7c0c5f50ec0c")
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
                    json.dumps({"device": "7C:0C:5F:50:EC:0C", "event": "wake"}).encode(),
                    json.dumps({"device": "7c0c5f50ec0c"}).encode()):
            with self.assertRaises(ValueError):
                self.store.add(raw)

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
