# AvianVisitors frame on a XIAO ESP32-S3

A port of the [AvianVisitors](https://github.com/Twarner491/AvianVisitors) e-ink
frame from a Raspberry Pi + Inky Impression to a Seeed XIAO ESP32-S3 on the
ePaper Display Board EE02 with the 13.3" Spectra 6 panel (1200x1600, the same
glass as the original).

![preview](preview.png)

Upstream's frame Pi renders the collage in headless Chromium and drives the
panel. An ESP32 cannot run a browser, so the two jobs are split:

- `server/` is a container that runs upstream's `frame/` code unmodified, from
  upstream's `config.toml`, and serves the result as panel-ready pixels. Every
  upstream source works: BirdWeather by ZIP or station, your own station
  (`base_url`), or a published frame image (`image_url`).
- `firmware/` is the ESP32 half of upstream's `display.py`: wake, ask whether
  the birds changed, redraw only if they did or a heal is due and it is not
  quiet hours, then deep sleep. A failed fetch or push keeps the last image.

## Render host

```bash
cd server
docker compose up -d --build
```

Open `http://HOST:8099/` and pick where the birds come from. The page edits
upstream's `config.toml` (kept in the `birdframe-config` volume), shows what
the panel will draw, and re-renders on save. It has no login, so keep it on
your LAN. The upstream commit is pinned by `AVIAN_REF` in the Dockerfile.

Upstream lays the collage out for an A5 mat. This host defaults to a bare
panel instead (`opening = 0.95`, collage at 90% of its width, shot at 3x);
the Panel sliders bring the mat back.

## Firmware

```bash
cd firmware
cp include/config.example.h include/config.h   # Wi-Fi and the host URL
uvx platformio run -t upload                   # first flash, over USB
```

The board sleeps between polls, so its USB port is usually gone: hold BOOT
while plugging it in to flash over USB again.

### Updates over Wi-Fi

```bash
uvx platformio run -e ota -t upload --upload-port http://HOST:8099
```

This publishes the build to the host (the settings page's Firmware section
does the same, as does dropping a `firmware.bin` into the data volume). A
sleeping frame has its radio off and cannot be reached, so it installs the
build when it next wakes: within one poll interval, or at once if you press
its reset button. Each build is tried once; a build that cannot join Wi-Fi
needs a USB flash to recover.

## Protocol

`GET /meta?fw=<running md5>` returns `key=value` lines: `sig` (upstream's
change signature, extended with the look settings), `crc` and `size` of the
frame, `now`, `quiet`, `heal_hours`, `rotate`, `poll`, and `fw` when a build is
published. `GET /frame.bin?sig=…` returns 960000 bytes: 1200x1600 controller
colour codes, row-major from the top-left, two pixels per byte, left pixel in
the high nibble. `GET /firmware.bin` returns the published build.

## License

AvianVisitors and its artwork are CC-BY-NC-SA-4.0; the container fetches them
at build time. The panel init sequence follows Seeed_GFX's T133A01 driver.
