#!/usr/bin/env python3
"""Build one asset pack for every illustration set in upstream's catalog, and
the built-in one a frame has unless its owner picks a set.

A frame's owner picks a set on the setup page and the frame fetches that pack
from the update feed. This runs in the render-host container, like
build_pack.py, which it calls once per set:

  docker run --rm --shm-size 1g -v "$PWD/tools:/tools:ro" -v "$PWD/packs:/out" \\
      avian-birdframe python /tools/build_sets.py /out

It writes OUT/<key>.bin for each set that fits the frame's flash and
OUT/sets.json, the list tools/publish.py puts in the manifest and compiles
into the firmware. A set that will not build or fit is left out with a note;
it does not stop the others.

Drawing them all takes an hour and most releases change none, so with --reuse
URL this builds nothing: it fetches from that release the packs that would come
out the same, and prints which are left to build. A release says what its packs
were made from in recipes.json.

How a set is built depends on what it is:
- a small set is a region's additions, so its birds join the built-in ones
  (for a style other than the built-in one, that style's own base set);
- a large set is a whole region, so the pack holds its birds alone, without
  flight poses if that is what it takes to fit.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CATALOG = "https://avianvisitors.com/api/bundles/catalog/community-v1.json"
BUILT_IN = "built-in"  # the key of the built-in pack, which is not one of the sets
BUILT_IN_STYLE = "japanese-woodblock"
WHOLE_REGION = 100   # sets with at least this many birds stand alone
# Frames change to this set by themselves for the holidays (settings.h). It is
# the built-in birds in Santa hats, so it takes the built-in pack's extra birds
# too: hatless, but not missing for two weeks.
WITH_MORE = "holiday-woodblock"
MORE_BIRDS_FROM = "official-japanese-woodblock-us"  # build_pack.py's --more
NAME_CHARS = 60      # as much of a set's name as the setup page shows


def plans(catalog):
    """(key, name, bundle ids, stands alone) for the built-in pack and each set
    worth building."""
    # $PACK_BUNDLES can change the built-in art: bundle IDs for build_pack.py.
    yield BUILT_IN, "", os.environ.get("PACK_BUNDLES", "").replace(",", " ").split(), False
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


def options(key, bundles, alone):
    """What to tell build_pack.py, less the paths."""
    # The extra birds are drawn like upstream's own, and fit beside those.
    more = key == WITH_MORE or (key == BUILT_IN and not bundles)
    return [arg for b in bundles for arg in ("--bundle", b)] + ["--bundle-only"] * alone + ["--more"] * more


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "avianvisitors-esp32 pack builder"})
    with urllib.request.urlopen(request, timeout=60) as answer:
        return answer.read()


def recipes(catalog):
    """key -> a hash of all that goes into that pack, except the setup screen,
    which has its own entry: a pack can be given a new one."""
    def read(*path):
        with open(os.path.join(HERE, *path), "rb") as f:
            return f.read()

    def digest(*parts):
        return hashlib.sha256(b"".join(hashlib.sha256(p).digest() for p in parts)).hexdigest()

    # The image the packs are drawn in. The server's own files are not part of it.
    image = b"\n".join(line for line in read("..", "server", "Dockerfile").splitlines()
                       if not line.startswith((b"#", b"COPY")))
    versions = {p["id"]: p["manifest"]["sha256"] for p in catalog["packs"]}
    found = {"setup-screen": digest(image, read("setup_screen.py"), read("..", "server", "panel.py"))}
    for key, _, bundles, alone in plans(catalog):
        told = options(key, bundles, alone)
        used, extra = list(bundles), b""
        if "--more" in told:
            used, extra = used + [MORE_BIRDS_FROM], read("more_birds.txt")
        found[key] = digest(image, read("build_pack.py"), read("capture.py"), extra,
                            json.dumps([told, [versions.get(b) for b in used]]).encode())
    return found


def reuse(catalog, release, out):
    """Puts into `out` the packs of `release` (the URL its files are under)
    that need no building, their sets.json and everyone's recipes.json. Prints
    the workflow's outputs: the keys left to build, and whether the packs
    fetched have the setup screen of now."""
    now = recipes(catalog)
    with open(os.path.join(out, "recipes.json"), "w") as f:
        json.dump(now, f, indent=1)
    try:
        then = json.loads(fetch(f"{release}/recipes.json"))
        manifest = json.loads(fetch(f"{release}/manifest.json"))
    except urllib.error.HTTPError as error:
        if error.code != 404:
            raise
        then = manifest = {}
    packs = {BUILT_IN: manifest.get("assets"), **manifest.get("art", {})}
    kept, left = [], []
    for key, name, *_ in plans(catalog):
        if then.get(key) != now[key] or not packs.get(key):
            left.append(key)
            continue
        data = fetch(f"{release}/{packs[key]['file']}")
        if hashlib.md5(data).hexdigest() != packs[key]["md5"]:
            raise SystemExit(f"{key}: the pack in that release is damaged")
        with open(os.path.join(out, key + ".bin"), "wb") as f:
            f.write(data)
        kept.append({"key": key, "name": name, "file": key + ".bin"})
    with open(os.path.join(out, "sets.json"), "w") as f:
        json.dump(kept, f, indent=1)
    print("sets=" + json.dumps(left))
    print("screen=" + ("current" if not kept or then.get("setup-screen") == now["setup-screen"] else "old"))
    print(f"kept {len(kept)} packs, {len(left)} to build", file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--reuse", metavar="URL", help="fetch what can be kept from the release whose files are under URL, "
                                                   "print the rest, and build nothing")
    ap.add_argument("--only", help="comma-separated set ids, to build a few")
    ap.add_argument("--bundle-cache", metavar="DIR", help="keep downloaded bundles here between builds")
    args = ap.parse_args()
    catalog = json.loads(fetch(CATALOG))
    os.makedirs(args.out, exist_ok=True)
    if args.reuse:
        return reuse(catalog, args.reuse, args.out)
    sets = []
    for key, name, bundles, alone in plans(catalog):
        if args.only and key not in args.only.split(","):
            continue
        path = os.path.join(args.out, key + ".bin")
        base = [sys.executable, os.path.join(HERE, "build_pack.py"), path]
        for option in options(key, bundles, alone):
            base += [option, os.path.join(HERE, "more_birds.txt")] if option == "--more" else [option]
        if args.bundle_cache:
            base += ["--bundle-cache", args.bundle_cache]
        env = dict(os.environ, PACK_BUNDLES="")
        # The built-in pack is never cut down: better that the release stops.
        for extra in ([],) if key == BUILT_IN else ([], ["--no-flight"]):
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
    print(f"built {len(sets)} packs")


if __name__ == "__main__":
    main()
