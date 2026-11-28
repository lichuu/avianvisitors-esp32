#!/usr/bin/env bash
# Merge the standalone build and the asset pack into one image that flashes
# from offset 0: what the web installer writes.
#   tools/make_factory.sh out/factory.bin
set -euo pipefail
cd "$(dirname "$0")/../firmware"
build=.pio/build/standalone
boot_app0="$(find ~/.platformio/packages -path '*partitions/boot_app0.bin' | head -1)"
# Offsets are the rows of partitions_standalone.csv.
uvx --from 'esptool==4.8.1' esptool.py --chip esp32s3 merge_bin --flash_size 16MB -o "$(realpath -m "$OLDPWD/$1")" \
  0x0 "$build/bootloader.bin" \
  0x8000 "$build/partitions.bin" \
  0xe000 "$boot_app0" \
  0x10000 "$build/firmware.bin" \
  0x510000 assets.bin
