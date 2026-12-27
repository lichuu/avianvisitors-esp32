# Hosted build

A server draws the picture with the original project's own code, and the frame
downloads it. The server also runs a website with stats and recordings.

- [Start the server](#start-the-server)
- [Flash the frame](#flash-the-frame)
- [Update the frame over Wi-Fi](#update-the-frame-over-wi-fi)
- [Website](#website)
- [Protocol](#protocol)

## Start the server

```bash
cd server
docker compose up -d --build
```

Set `TZ` in `compose.yaml` to your time zone first, because quiet hours use it.

Then open `http://HOST:8098/` and choose where the birds come from. The page
shows what the panel will draw and redraws it when you save.

The server uses two ports:

| Port | What it serves | Who should reach it |
|---|---|---|
| 8098 | Settings | **Your home network only.** It has no login. |
| 8099 | The frame's picture and the website | Safe to publish. It can't change the settings. |

If the frame is on another network, publish port 8099 with a reverse proxy or
tunnel.

Settings are stored in the original project's `config.toml`, in the
`birdframe-config` volume. The version of the original project is pinned by
`AVIAN_REF` in the Dockerfile.

The original lays the collage out for an A5 mat. This server assumes a bare
panel instead (`opening = 0.95`, collage at 90% of its width, captured at 3x).
If you use a mat, adjust the Panel sliders on the settings page.

## Flash the frame

```bash
cd firmware
cp include/config.example.h include/config.h   # then enter your Wi-Fi and server address
uvx platformio run -e hosted -t upload
```

The first flash is over USB. If the port is missing, hold BOOT while plugging
the board in.

## Update the frame over Wi-Fi

```bash
cd firmware
uvx platformio run -e ota -t upload --upload-port http://HOST:8098
```

This gives the new build to the server. You can also upload it in the Firmware
section of the settings page, or put a `firmware.bin` in the data volume.

The frame installs it the next time it wakes. To install it right away, press
the board's reset button.

Each build is tried once. If a build can't join the Wi-Fi, you have to flash the
frame over USB.

## Website

Port 8099 serves the original project's website, unmodified: the collage, stats,
an atlas of stamps, and a postcard with recordings for each bird.

The original site reads a BirdNET-Pi through PHP. This server has neither, so
`server/website.py` answers the same requests (`birdnet-api.php`, `wiki.php`,
`cutout.php`, `recording.php`) with data from BirdWeather, for the same station
or area the frame shows.

- **History.** It starts with the last 7 days and then checks every
  `CHECK_SECONDS`. Detections are kept for `SITE_RETAIN_DAYS` (90). Each
  species' first and best detections are kept for good, so the life list keeps
  its dates.
- **Descriptions** come from BirdWeather's copy of the Wikipedia summary.
- **Recordings** are passed on from BirdWeather. Some stations upload clips so
  quiet that they sound silent, so the server makes those louder.
- **Admin menu.** It is hidden, and none of its endpoints exist.

An earlier rebuild of the site in Svelte is on the `svelte-site` branch.

## Protocol

For anyone writing their own server or frame. All three are `GET` requests to
port 8099.

**`/meta?fw=<md5 of the running firmware>`** returns `key=value` lines:

| Key | Meaning |
|---|---|
| `sig` | Changes when the picture does: the original's signature plus the layout settings |
| `crc`, `size` | Checksum and size of the picture |
| `now` | The current time |
| `quiet` | 1 during quiet hours |
| `heal_hours` | Redraw after this many hours even if nothing has changed |
| `rotate` | 270 if the frame hangs the other way up, otherwise 90 |
| `poll` | Seconds to sleep before asking again |
| `fw` | Present when a firmware build has been published |

**`/frame.bin?sig=<sig>`** returns the picture as 960,000 bytes: 1200x1600
pixels, row by row from the top left, two pixels per byte with the left pixel in
the high four bits. Each value is one of the panel controller's colour codes. If the
picture has changed since `/meta`, the answer is a 409: ask for `/meta` again.

**`/firmware.bin`** returns the published firmware.
