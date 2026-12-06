#!/usr/bin/env python3
"""Sign and package firmware and artwork updates for standalone frames.

Frames poll a small signed manifest once a day (firmware/src/standalone/
update.cpp). The release workflow runs this; it also works by hand.

  tools/publish.py init --url https://USER.github.io/REPO/ota
      Creates your signing key (once) and writes firmware/include/update_config.h,
      which is committed: it holds the URL and the public half of the key.

  tools/publish.py build --version 1.2.3
      Writes dist/: the firmware and asset pack under content-named files, a
      signed manifest.json, and a web-installer manifest for factory.bin.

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
PACK_FORMAT = 1  # collage::PACK_FORMAT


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


def build(version, env="standalone"):
    built = os.path.join(ROOT, "firmware", ".pio", "build", env, "firmware.bin")
    for path in (KEY, CONFIG, built, ASSETS):
        if not os.path.exists(path):
            raise SystemExit(f"missing {path}")
    firmware = open(built, "rb").read()
    assets = open(ASSETS, "rb").read()
    if assets[:4] != b"AVPK" or int.from_bytes(assets[4:6], "little") != PACK_FORMAT:
        raise SystemExit("assets.bin is not a pack this firmware reads")
    fw_md5, pack_md5, pack_id = hashlib.md5(firmware).hexdigest(), hashlib.md5(assets).hexdigest(), assets[36:52].hex()
    manifest = json.dumps({
        "version": version,
        "firmware": {"file": f"firmware-{fw_md5}.bin", "md5": fw_md5, "size": len(firmware)},
        "assets": {"file": f"assets-{pack_id}.bin", "id": pack_id, "md5": pack_md5, "size": len(assets),
                   "format": PACK_FORMAT},
    }, indent=1).encode()
    shutil.rmtree(DIST, ignore_errors=True)
    os.makedirs(DIST)
    for name, payload in ((f"firmware-{fw_md5}.bin", firmware), (f"assets-{pack_id}.bin", assets),
                          ("manifest.json", manifest)):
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
    sub.add_parser("init").add_argument("--url", required=True)
    args = ap.parse_args()
    init(args.url) if args.command == "init" else build(args.version, args.env)


if __name__ == "__main__":
    sys.exit(main())
