# `platformio run -e standalone -t uploadassets` flashes assets.bin (built by
# tools/build_pack.py) into the assets partition.
Import("env")

ASSETS_OFFSET = "0x510000"  # the assets row of partitions_standalone.csv
# Without a port esptool tries every serial device in turn, which is slow and noisy.
PORT = '--port "$UPLOAD_PORT" ' if env.subst("$UPLOAD_PORT") else ""

env.AddCustomTarget(
    "uploadassets",
    None,
    '"$PYTHONEXE" "$UPLOADER" --chip esp32s3 ' + PORT + '--baud $UPLOAD_SPEED write_flash '
    + ASSETS_OFFSET + ' "$PROJECT_DIR/assets.bin"',
    title="Upload asset pack",
    description="Flash assets.bin to the assets partition",
)
