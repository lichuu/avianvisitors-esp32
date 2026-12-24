#!/usr/bin/env python3
"""Sign and package firmware and artwork updates for standalone frames.

Frames poll a small signed manifest once a day (firmware/src/standalone/
update.cpp). The release workflow runs this; it also works by hand.

  tools/publish.py init --url https://USER.github.io/REPO/ota
      Creates your signing key (once) and writes firmware/include/update_config.h,
      which is committed: it holds the URL and the public half of the key.

  tools/publish.py build --version 1.2.3 [--sets DIR]
      Writes dist/: the firmware and asset pack under content-named files, a
      signed manifest.json, and a web-installer manifest for factory.bin.
      --sets adds the packs tools/build_sets.py built: the illustration sets
      an owner can choose on the setup page.

  tools/publish.py sets DIR
      Writes firmware/include/art_sets.h, the list of those sets the setup
      page shows. Run it before building the firmware that goes in the feed.

The private key lives in ~/.config/avian-frame/ (and, for the workflow, in the
UPDATE_SIGNING_KEY repository secret). Lose it and frames in the field can no
longer be updated except over USB, so back it up.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY = os.path.expanduser(os.environ.get("AVIAN_UPDATE_KEY", "~/.config/avian-frame/update_key.pem"))
CONFIG = os.path.join(ROOT, "firmware", "include", "update_config.h")
FIRMWARE = os.path.join(ROOT, "firmware", ".pio", "build", "standalone", "firmware.bin")
ASSETS = os.path.join(ROOT, "firmware", "assets.bin")
DIST = os.path.join(ROOT, "dist")
SETS = os.path.join(ROOT, "firmware", "include", "art_sets.h")
PACK_FORMAT = 1  # collage::PACK_FORMAT
BUILT_IN = "built-in"  # the pack of tools/build_sets.py that is not a set to choose


def read_sets(directory):
    """The sets under `directory` (any depth: one sets.json per build job), as
    (key, name, path of its pack), sorted by name."""
    found = {}
    for folder, _, files in os.walk(directory):
        if "sets.json" in files:
            for entry in json.load(open(os.path.join(folder, "sets.json"))):
                if entry["key"] == BUILT_IN:
                    continue
                found[entry["key"]] = (entry["key"], entry["name"], os.path.join(folder, entry["file"]))
    return sorted(found.values(), key=lambda s: s[1])


def read_recipes(directory, keys):
    """What the packs in this release were made from, for the next release to
    see which it can keep. None if tools/build_sets.py --reuse did not run."""
    for folder, _, files in os.walk(directory):
        if "recipes.json" in files:
            made = json.load(open(os.path.join(folder, "recipes.json")))
            return {key: made[key] for key in ("setup-screen", BUILT_IN, *keys) if key in made}
    return None


def pack_entry(path):
    data = open(path, "rb").read()
    if data[:4] != b"AVPK" or int.from_bytes(data[4:6], "little") != PACK_FORMAT:
        raise SystemExit(f"{path} is not a pack this firmware reads")
    pack_id = data[36:52].hex()
    return data, {"file": f"assets-{pack_id}.bin", "id": pack_id, "md5": hashlib.md5(data).hexdigest(),
                  "size": len(data), "format": PACK_FORMAT}


def write_sets(directory):
    def quoted(text):
        return json.dumps(text, ensure_ascii=True)  # a C string literal, near enough: names are plain text
    rows = "".join(f"    {{{quoted(key)}, {quoted(name)}}},\n" for key, name, _ in read_sets(directory))
    with open(SETS, "w") as f:
        f.write("// The illustration sets the update feed offers besides the built-in art, for\n"
                "// the setup page's Artwork list. Written by tools/publish.py sets.\n#pragma once\n\n"
                "struct ArtSet {\n  const char *key, *name;\n};\n\n// Ends with a null key.\n"
                f"constexpr ArtSet ART_SETS[] = {{\n{rows}    {{nullptr, nullptr}},\n}};\n")
    print(f"wrote {os.path.relpath(SETS, ROOT)}: {rows.count(chr(10))} sets")


def openssl(*args, data=None):
    return subprocess.run(["openssl", *args], input=data, capture_output=True, check=True).stdout


def init(url):
    if not os.path.exists(KEY):
        os.makedirs(os.path.dirname(KEY), mode=0o700, exist_ok=True)
        openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", KEY)
        os.chmod(KEY, 0o600)
        print(f"created signing key {KEY}; back it up")
    public = openssl("ec", "-in", KEY, "-pubout").decode()
    lines = " \\\n".join(f'  "{line}\\n"' for line in public.strip().splitlines())
    with open(CONFIG, "w") as f:
        f.write("// Over-the-air updates for the standalone build. Written by tools/publish.py init.\n"
                "// Delete this file to build a frame that never checks for updates.\n#pragma once\n\n"
                "// Where the release workflow publishes the update feed. A build can point\n"
                "// somewhere else with -D UPDATE_URL=... (the bench build does, to try an update).\n"
                f'#ifndef UPDATE_URL\n#define UPDATE_URL "{url.rstrip("/")}"\n#endif\n\n'
                "// The public half of the signing key. Frames install only what it signed.\n"
                f"#define UPDATE_PUBLIC_KEY \\\n{lines}\n")
    print(f"wrote {os.path.relpath(CONFIG, ROOT)}; now build and flash the standalone firmware")


def build(version, env="standalone", sets=None):
    built = os.path.join(ROOT, "firmware", ".pio", "build", env, "firmware.bin")
    for path in (KEY, CONFIG, built, ASSETS):
        if not os.path.exists(path):
            raise SystemExit(f"missing {path}")
    firmware = open(built, "rb").read()
    assets, stock = pack_entry(ASSETS)
    fw_md5 = hashlib.md5(firmware).hexdigest()
    files = {f"firmware-{fw_md5}.bin": firmware, stock["file"]: assets}
    # "assets" is the built-in art, what a frame takes unless its owner chose
    # a set; "art" holds the sets, by the key the setup page stores.
    art = {}
    for key, _, path in read_sets(sets) if sets else ():
        data, art[key] = pack_entry(path)
        files[art[key]["file"]] = data
    manifest = {"version": version,
                "firmware": {"file": f"firmware-{fw_md5}.bin", "md5": fw_md5, "size": len(firmware)},
                "assets": stock}
    if art:
        manifest["art"] = art
    manifest = json.dumps(manifest, indent=1).encode()
    files["manifest.json"] = manifest
    recipes = read_recipes(sets, art) if sets else None
    if recipes:
        files["recipes.json"] = json.dumps(recipes, indent=1).encode()
    shutil.rmtree(DIST, ignore_errors=True)
    os.makedirs(DIST)
    for name, payload in files.items():
        with open(os.path.join(DIST, name), "wb") as f:
            f.write(payload)
    signature = openssl("dgst", "-sha256", "-sign", KEY, data=manifest)
    with open(os.path.join(DIST, "manifest.sig"), "wb") as f:
        f.write(base64.b64encode(signature) + b"\n")
    # ESP Web Tools manifest for the installer page: one image, whole flash.
    with open(os.path.join(DIST, "install.json"), "w") as f:
        json.dump({"name": "Avian Visitors frame", "version": version, "new_install_prompt_erase": True,
                   "builds": [{"chipFamily": "ESP32-S3", "parts": [{"path": "factory.bin", "offset": 0}]}]}, f, indent=1)
    print(manifest.decode())
    print(f"\nwrote {os.path.relpath(DIST, ROOT)}/")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    builder = sub.add_parser("build")
    builder.add_argument("--version", default="dev")
    builder.add_argument("--env", default="standalone", help="the PlatformIO build to publish (bench, to try an update)")
    builder.add_argument("--sets", metavar="DIR", help="packs from tools/build_sets.py to offer as illustration sets")
    sub.add_parser("init").add_argument("--url", required=True)
    sub.add_parser("sets").add_argument("directory")
    args = ap.parse_args()
    if args.command == "init":
        init(args.url)
    elif args.command == "sets":
        write_sets(args.directory)
    else:
        build(args.version, args.env, args.sets)


if __name__ == "__main__":
    sys.exit(main())
