#!/usr/bin/env python3
"""Build one asset pack for every illustration set in upstream's catalog.

A frame's owner picks a set on the setup page and the frame fetches that pack
from the update feed. This runs in the render-host container, like
build_pack.py, which it calls once per set:

  docker run --rm --shm-size 1g -v "$PWD/tools:/tools:ro" -v "$PWD/packs:/out" \\
      avian-birdframe python /tools/build_sets.py /out

It writes OUT/<key>.bin for each set that fits the frame's flash and
OUT/sets.json, the list tools/publish.py puts in the manifest and compiles
into the firmware. A set that will not build or fit is left out with a note;
it does not stop the others.

How a set is built depends on what it is:
- a small set is a region's additions, so its birds join the built-in ones
  (for a style other than the built-in one, that style's own base set);
- a large set is a whole region, so the pack holds its birds alone, without
  flight poses if that is what it takes to fit.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CATALOG = "https://avianvisitors.com/api/bundles/catalog/community-v1.json"
BUILT_IN_STYLE = "japanese-woodblock"
WHOLE_REGION = 100   # sets with at least this many birds stand alone
# Frames change to this set by themselves for the holidays (settings.h). It is
# the built-in birds in Santa hats, so it takes the built-in pack's extra birds
# too: hatless, but not missing for two weeks.
WITH_MORE = "holiday-woodblock"
NAME_CHARS = 60      # as much of a set's name as the setup page shows


def plans(catalog):
    """(key, name, bundle ids, stands alone) for each set worth building."""
    # Ids become file names, artifact names and C strings: take only plain ones.
    packs = [p for p in catalog["packs"]
             if p.get("availability") == "installable" and re.fullmatch(r"[a-z0-9][a-z0-9-]{0,63}", p["id"])]
    # A style's base set: the one covering the built-in birds' region.
    bases = {p["style"]["id"]: p["id"] for p in packs if p["species_count"] == 333}
    for p in sorted(packs, key=lambda p: (p["style"]["name"], p["coverage"]["label"])):
        style, count = p["style"]["id"], p["species_count"]
        alone = count >= WHOLE_REGION and p["id"] != bases.get(style)
        bundles = [p["id"]]
        if not alone and style != BUILT_IN_STYLE and p["id"] != bases.get(style):
            if style not in bases:
                print(f"{p['id']}: skipped, no base set in its style", file=sys.stderr)
                continue
            bundles.insert(0, bases[style])
        region = p["coverage"]["label"].split(":")[0].split(".")[0].split(" (")[0].strip()
        name = f"{p['style']['name']}: {region}"
        if not alone and p["id"] != bases.get(style):
            name += f" (adds {count} birds)"
        yield p["id"], name[:NAME_CHARS], bundles, alone


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out", nargs="?")
    ap.add_argument("--list", action="store_true", help="print the sets' ids as a JSON list and build nothing")
    ap.add_argument("--only", help="comma-separated set ids, to build a few")
    ap.add_argument("--bundle-cache", metavar="DIR", help="keep downloaded bundles here between builds")
    args = ap.parse_args()
    request = urllib.request.Request(CATALOG, headers={"User-Agent": "avianvisitors-esp32 pack builder"})
    catalog = json.load(urllib.request.urlopen(request, timeout=60))
    if args.list:
        print(json.dumps([key for key, *_ in plans(catalog)]))
        return
    if not args.out:
        ap.error("give the directory to write the packs to")
    os.makedirs(args.out, exist_ok=True)
    sets = []
    for key, name, bundles, alone in plans(catalog):
        if args.only and key not in args.only.split(","):
            continue
        path = os.path.join(args.out, key + ".bin")
        base = [sys.executable, os.path.join(HERE, "build_pack.py"), path]
        for b in bundles:
            base += ["--bundle", b]
        if args.bundle_cache:
            base += ["--bundle-cache", args.bundle_cache]
        if alone:
            base.append("--bundle-only")
        if key == WITH_MORE:
            base += ["--more", os.path.join(HERE, "more_birds.txt")]
        env = dict(os.environ, PACK_BUNDLES="")
        for extra in ([], ["--no-flight"]):
            print(f"== {key}: {name} {' '.join(extra)}", flush=True)
            if subprocess.run(base + extra, env=env).returncode == 0:
                sets.append({"key": key, "name": name, "file": key + ".bin"})
                break
        else:
            print(f"== {key}: left out, it did not build or does not fit", flush=True)
            if os.path.exists(path):
                os.remove(path)
    with open(os.path.join(args.out, "sets.json"), "w") as f:
        json.dump(sets, f, indent=1)
    print(f"built {len(sets)} sets")


if __name__ == "__main__":
    main()
