"""Health reports from standalone frames built with -D REPORT_URL.

A frame posts one small JSON object after a wake (see
firmware/src/standalone/report.cpp); the settings port lists them at /debug.
Only the fields below are kept and anything else is dropped, so a report can
never carry a network name, password, station or location. Reports arrive on
the public port (a frame away from home has no other way in), so anyone could
post one: storage is capped per frame and in frames (a new frame replaces the
one silent longest), and nothing in a report is acted on.
"""
from __future__ import annotations

import json
import os
import re
import sqlite3
import threading
import time

FIELDS = {
    "event": str, "build": str, "firmware": str, "previous": str, "outcome": str, "panel": str,
    "wake": str, "reset": str,
    "battery_mv": int, "battery_pct": int, "rssi": int, "channel": int, "awake_ms": int,
    "heap": int, "psram": int, "failures": int, "update_tries": int, "clock": int,
    "usb": bool, "charging": bool,
}
TEXT_LIMIT = 160
DEVICE = re.compile(r"[0-9a-f]{12}")
KEEP_PER_DEVICE = 500
MAX_DEVICES = 20
MAX_BODY = 4096


class Reports:
    def __init__(self, path: str):
        self.path = path
        self.lock = threading.Lock()
        os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
        with self._db() as db:
            db.execute("CREATE TABLE IF NOT EXISTS reports("
                       "id INTEGER PRIMARY KEY AUTOINCREMENT, device TEXT NOT NULL, at INTEGER NOT NULL, body TEXT NOT NULL)")
            db.execute("CREATE INDEX IF NOT EXISTS reports_device ON reports(device, id)")

    def _db(self):
        return sqlite3.connect(self.path, timeout=5)

    @staticmethod
    def clean(posted) -> tuple[str, dict]:
        """The device and the fields worth keeping, or ValueError."""
        if not isinstance(posted, dict):
            raise ValueError("a report is a JSON object")
        device = posted.get("device")
        if not isinstance(device, str) or not DEVICE.fullmatch(device):
            raise ValueError("device must be 12 lowercase hex digits")
        kept = {}
        for name, kind in FIELDS.items():
            value = posted.get(name)
            if kind is bool:
                if isinstance(value, bool):
                    kept[name] = value
            elif kind is int:
                if isinstance(value, int) and not isinstance(value, bool) and abs(value) < 2**53:
                    kept[name] = value
            elif isinstance(value, str):
                kept[name] = value[:TEXT_LIMIT]
        if "event" not in kept:
            raise ValueError("a report needs an event")
        return device, kept

    def add(self, raw: bytes, now: float | None = None) -> dict:
        try:
            posted = json.loads(raw)
        except (ValueError, UnicodeDecodeError):
            raise ValueError("not JSON") from None
        device, kept = self.clean(posted)
        at = int(now if now is not None else time.time())
        with self.lock, self._db() as db:
            # Oldest-heard-from first. A new frame takes the place of the one
            # silent longest, so made-up frames cannot keep a real one out.
            known = [row[0] for row in db.execute("SELECT device FROM reports GROUP BY device ORDER BY MAX(id)")]
            if device not in known:
                for stale in known[:max(0, len(known) - MAX_DEVICES + 1)]:
                    db.execute("DELETE FROM reports WHERE device = ?", (stale,))
            db.execute("INSERT INTO reports(device, at, body) VALUES(?, ?, ?)", (device, at, json.dumps(kept)))
            db.execute("DELETE FROM reports WHERE device = ? AND id NOT IN "
                       "(SELECT id FROM reports WHERE device = ? ORDER BY id DESC LIMIT ?)",
                       (device, device, KEEP_PER_DEVICE))
        return {"ok": True}

    def listing(self, limit: int = 100) -> dict:
        """Every frame, newest report first, with its recent reports."""
        limit = max(1, min(limit, KEEP_PER_DEVICE))
        with self._db() as db:
            devices = [row[0] for row in db.execute(
                "SELECT device FROM reports GROUP BY device ORDER BY MAX(id) DESC")]
            frames = []
            for device in devices:
                rows = db.execute("SELECT at, body FROM reports WHERE device = ? ORDER BY id DESC LIMIT ?",
                                  (device, limit)).fetchall()
                count = db.execute("SELECT COUNT(*) FROM reports WHERE device = ?", (device,)).fetchone()[0]
                frames.append({"device": device, "count": count,
                               "reports": [dict(json.loads(body), at=at) for at, body in rows]})
        return {"now": int(time.time()), "frames": frames}
