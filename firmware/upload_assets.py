# `platformio run -e standalone -t uploadassets` flashes assets.bin (built by
# tools/build_pack.py) into the assets partition.
Import("env")

ASSETS_OFFSET = "0x510000"  # the assets row of partitions_standalone.csv

env.AddCustomTarget(
    "uploadassets",
    None,
    '"$PYTHONEXE" "$UPLOADER" --chip esp32s3 --baud $UPLOAD_SPEED write_flash '
    + ASSETS_OFFSET + ' "$PROJECT_DIR/assets.bin"',
    title="Upload asset pack",
    description="Flash assets.bin to the assets partition",
)
