"""The settings the web UI edits, stored in upstream's config.toml.

The file stays a plain upstream frame config: the UI rewrites the keys below
and carries every other key through untouched, so hand-set options (shoot_*
tunables, basic-auth) survive a save.
"""
from __future__ import annotations

import json
import os
import re
import tomllib

SOURCES = ("zip", "station", "mirror", "image")

# name: (type, low, high). Strings are bounded by length.
FIELDS = {
    "zip": (str, 0, 16),
    "bw_country": (str, 2, 2),
    "bw_station_id": (str, 0, 12),
    "bw_days": (int, 1, 30),
    "base_url": (str, 0, 300),
    "image_url": (str, 0, 600),
    "hours": (int, 1, 168),
    "shoot_title": (str, 0, 60),
    "shoot_subtitle": (str, 0, 60),
    "bird_names": (bool, None, None),
    "saturation": (float, 0, 1),
    "opening": (float, 0.3, 1),
    "mat": (float, 0, 0.5),
    "collage_frac": (float, 0.4, 1),
    "rotate": (int, 90, 270),
    "quiet_start": (int, 0, 23),
    "quiet_end": (int, 0, 23),
    "heal_hours": (int, 1, 168),
    "poll_seconds": (int, 60, 86400),
}


def read(path):
    try:
        with open(path, "rb") as f:
            return tomllib.load(f)
    except FileNotFoundError:
        return {}


def source_of(cfg):
    if cfg.get("species_source") == "birdweather":
        return "station" if cfg.get("bw_station_id") not in (None, "", 0) else "zip"
    if cfg.get("shoot"):
        return "mirror"
    return "image" if cfg.get("image_url") else "zip"


def form(cfg):
    """`cfg` is the effective config (defaults + file) as the UI shows it."""
    values = {name: cfg.get(name) for name in FIELDS}
    values["bw_station_id"] = str(values["bw_station_id"] or "")
    values["source"] = source_of(cfg)
    return values


def _coerce(name, value):
    kind, low, high = FIELDS[name]
    if kind is bool:
        if not isinstance(value, bool):
            raise ValueError(f"{name} must be true or false")
        return value
    if kind is str:
        if not isinstance(value, str):
            raise ValueError(f"{name} must be text")
        value = value.strip()
        if any(ord(c) < 32 for c in value) or not low <= len(value) <= high:
            raise ValueError(f"{name} must be {low} to {high} characters")
        return value
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{name} must be a number")
    if kind is int and value != int(value):
        raise ValueError(f"{name} must be a whole number")
    if not low <= value <= high:
        raise ValueError(f"{name} must be between {low} and {high}")
    return kind(value)


def apply(raw, posted):
    """Return `raw` with the posted form applied; ValueError names a bad field."""
    if not isinstance(posted, dict):
        raise ValueError("expected a JSON object")
    source = posted.get("source")
    if source not in SOURCES:
        raise ValueError("source must be one of " + ", ".join(SOURCES))
    new = dict(raw)
    for name in FIELDS:
        if name in posted:
            new[name] = _coerce(name, posted[name])
    if new.get("rotate", 90) not in (90, 270):
        raise ValueError("rotate must be 90 or 270")

    def need(name, pattern, hint):
        if not re.fullmatch(pattern, str(new.get(name) or "")):
            raise ValueError(f"{name}: {hint}")

    # Upstream allows exactly one BirdWeather locator, and picks its source
    # from species_source / shoot / image_url.
    if source == "zip":
        need("zip", r"[A-Za-z0-9 -]{2,16}", "enter a ZIP or postal code")
        new.update(species_source="birdweather", bw_station_id="", shoot=True)
    elif source == "station":
        need("bw_station_id", r"[0-9]{1,12}", "enter the number at the end of the station's page URL")
        new.update(species_source="birdweather", zip="", shoot=True)
    elif source == "mirror":
        need("base_url", r"https?://\S+", "enter the station's http(s) address")
        new.update(species_source="", shoot=True)
    else:
        need("image_url", r"https?://\S+", "enter the image's http(s) address")
        new.update(species_source="", shoot=False)
    return new


def _toml(value):
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)):
        return repr(value)
    if isinstance(value, str):
        return json.dumps(value)
    raise ValueError(f"cannot store {type(value).__name__} in config.toml")


def write(path, raw):
    lines = ["# AvianVisitors frame config (upstream format). Saved by the web UI.\n"]
    lines += [f"{key} = {_toml(value)}\n" for key, value in raw.items()]
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.writelines(lines)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)
