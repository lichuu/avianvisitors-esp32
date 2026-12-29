# Development

Building and releasing the standalone build. For the other one, see
[Hosted build](hosted.md).

- [Build and flash](#build-and-flash)
- [Artwork packs](#artwork-packs)
- [Testing on the bench](#testing-on-the-bench)
- [Drawing a picture on a PC](#drawing-a-picture-on-a-pc)
- [Charging detection](#charging-detection)
- [Releases](#releases)

You need Docker and [uv](https://docs.astral.sh/uv/). Run the commands from the
top of the repo unless they start with a `cd`.

## Build and flash

The board can't run a browser, which is how the original project draws its
collage. The birds, their outlines and their name labels are therefore drawn
ahead of time and stored in one file, the **asset pack**. The board arranges
them using the original's sizing and packing rules.

1. Build the asset pack:

   ```bash
   docker build -t avian-birdframe server
   docker run --rm --shm-size 1g -v "$PWD/tools:/tools:ro" -v "$PWD/firmware:/out" \
       avian-birdframe python /tools/build_pack.py /out/assets.bin --more /tools/more_birds.txt
   ```

2. Flash the firmware and the pack:

   ```bash
   cd firmware
   uvx platformio run -e standalone -t upload
   uvx platformio run -e standalone -t uploadassets
   ```

**Your build will be replaced if you leave updates on.** The repo's
`firmware/include/update_config.h` points at this project's update feed, and a
frame installs whatever that feed has if it differs from its own firmware or
artwork. Delete the file to build a frame that never checks, or
[set up your own feed](#using-your-own-update-feed).

**If the USB port is missing**, the frame is asleep. Hold BOOT while plugging it
in. To switch between the standalone and hosted builds, flash the other one.
Saved settings survive.

## Artwork packs

`build_pack.py` options:

| Option | Effect |
|---|---|
| `--more FILE` | Adds the birds listed in the file, from the original's set for the whole United States |
| `--bundle ID` | Uses a set from [avianvisitors.com/bundles](https://avianvisitors.com/bundles). Repeat it to combine regions of one style. |
| `--bundle-cache DIR` | Keeps downloaded sets between builds |
| `--no-flight` | Leaves out the flying poses, which halves the pack |
| `--title`, `--subtitle` | Changes the title |

For example, to build with a set (copy its ID from the page):

```bash
docker run --rm --shm-size 1g -v "$PWD/tools:/tools:ro" -v "$PWD/firmware:/out" \
    avian-birdframe python /tools/build_pack.py /out/assets.bin --bundle <BUNDLE_ID>
```

- **Birds the set lacks** keep the built-in artwork. Most sets only add a
  region's birds, so this is normal.
- **Size limit.** The frame has 11.4 MB for artwork and the built-in pack uses
  10.9 MB. The builder refuses a pack that won't fit. Small sets (20 to 54
  birds) fit beside the original 333 birds. Large ones need `--no-flight`.
- **Licences.** Each set has its own, currently CC BY-NC-SA 4.0 for all of them.
  The builder prints the credit line to pass on with the frame.
- **Checks.** The original project's installer downloads each set and verifies
  every file against its catalog.

The pack holds the illustrations at 320 px, their outlines for packing, and
every name label at three sizes. If a tight curve runs a label's letters
together, the builder captures it again at a slightly different size.

## Testing on the bench

The `bench` build is the standalone frame for your desk. It takes commands over
USB instead of sleeping, works with or without a panel, and can send back the
picture it would have drawn. **Never leave it on a frame that is going on a
wall.**

Flash it:

```bash
cd firmware
uvx platformio run -e bench -t upload -t uploadassets --upload-port /dev/ttyACM0
```

Then, from the top of the repo, send it commands with `tools/bench.py`:

```bash
alias bench='uv run --with pyserial --with pillow tools/bench.py'

bench status
bench run shot frame.png          # a real refresh over Wi-Fi, saved as a PNG
bench "birds Cyanocitta cristata=40;Corvus brachyrhynchos=22" shot demo.png
bench "panel on" probe            # with a panel attached
bench help                        # all commands
```

Other commands open the setup page, check the network, set the clock to try the
redraw schedule, and put the board into real deep sleep.

## Drawing a picture on a PC

`tools/render_host.cpp` runs the board's renderer without a board:

```bash
g++ -O2 -std=c++17 -Ifirmware/lib/collage tools/render_host.cpp firmware/lib/collage/collage.cpp -o render_host
./render_host firmware/assets.bin frame.bin "Cyanocitta cristata=40" "Poecile atricapillus=25"
```

## Charging detection

The EE02 connects neither USB power nor the charger's status to the ESP32, so a
cable can't wake the frame. Instead the frame wakes every half hour with the
radio off, reads the battery's voltage and looks for the step that charging
causes. While it's charging, and for ten minutes after, it does so once a minute.

The code is in `firmware/lib/charge` and its test is `tools/charge_test.cpp`. To
see the step on a real battery, run `bench "watch 120"`, which prints the
voltage every second.

## Releases

Push a tag like `v1.2.3` to release. The workflow then:

1. builds the firmware and an asset pack for every set in the original's catalog
2. signs the update manifest
3. attaches everything to a GitHub release
4. redeploys the Pages site

A pack can take 40 minutes to draw, so packs that haven't changed are reused
from the last release. `recipes.json` in each release records what its packs
were made from.

The Pages site has two parts:

- the [web installer](https://lichuu.github.io/avianvisitors-esp32/)
- `ota/`, the feed frames check for updates. They verify the signature on
  `manifest.json` against the key in `update_config.h` before installing
  anything.

`tools/build_sets.py` decides how each set is packed. A small set joins the
built-in birds, or its own style's base set if it is in another style. A set of
100 birds or more gets a pack of its own, without flying poses if it needs the
room. A set that still doesn't fit is left out.

To change the artwork a new frame starts with, set the repository variable
`PACK_BUNDLES` to one or more bundle IDs.

### Using your own update feed

1. Create a signing key and point the firmware at your site:

   ```bash
   tools/publish.py init --url https://USER.github.io/REPO/ota
   ```

   This writes `update_config.h`, which you commit, and puts the private key in
   `~/.config/avian-frame/`.

2. Add the contents of `update_key.pem` as the repository secret
   `UPDATE_SIGNING_KEY`.

**Back up the key.** Without it, frames already in use can only be updated over
USB.

### How a frame decides to keep an update

A new version stays on trial until it has been online, reached the update feed
again, and slept and woken three times. That takes a few minutes. If it crashes
or hangs first, the bootloader restores the previous version.

Artwork has no second copy to fall back on. There is room for one pack, so a new
one overwrites the old. If the download is interrupted, the panel keeps its
picture and the frame fetches the pack again the next time it wakes.
