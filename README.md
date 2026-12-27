# AvianVisitors frame for the ESP32

An e-ink picture frame that shows the birds being heard near you. It joins your
Wi-Fi, asks [BirdWeather](https://www.birdweather.com/) what has been heard,
and draws the birds as a collage. The more often a bird is heard, the larger it
is drawn.

This is a port of [AvianVisitors](https://github.com/Twarner491/AvianVisitors),
which runs on a Raspberry Pi. This version runs on a small ESP32 board and can
hang on the wall on a battery.

<img src="preview.png" alt="A collage of ten birds under the headline Heard Today" width="420">

## Parts

- Seeed XIAO ESP32-S3 **Plus** (the artwork needs its 16 MB of flash), with its
  Wi-Fi antenna attached
- Seeed ePaper Display Board EE02
- 13.3" Spectra 6 panel, 1200x1600
- A LiPo battery, if the frame should hang without a cable
- An A4 frame with an A5 mat. There is a [printed back cover](docs/printed-back.md)
  for the FLYJOE oak frame.

## Set it up

You need Chrome or Edge on a computer, and a phone.

1. Plug the board into the computer with a USB-C data cable.
2. Open the [web installer](https://lichuu.github.io/avianvisitors-esp32/) and
   click **Connect & install**. If no port is listed, hold the board's BOOT
   button while you plug it in.
3. On the phone, join the Wi-Fi network called **Avian Frame**. A setup page
   opens. If it doesn't, go to `http://192.168.4.1`.
4. Choose your home Wi-Fi (2.4 GHz), enter your postal code and country, and
   save.

The frame then draws its first picture. The panel flickers for about half a
minute each time it draws, which is normal.

## Use it

| Do this | What happens |
|---|---|
| Nothing | The picture changes when the birds do, at most every three hours. Updates install themselves. |
| Press REFRESH | The frame draws the latest birds and stays awake for three minutes. |
| Hold REFRESH for three seconds | The setup page comes back, for changing the Wi-Fi or anything else. |
| Plug in a cable | The frame charges and stays awake for half an hour. |

REFRESH is the board's KEY1 button. While the frame is awake, its settings are
also at <http://avian-frame.local/> on your home network.

The [owner's guide](docs/owners-guide.md) covers the settings, artwork, mat,
battery and updates.

## Two ways to run it

The steps above install the **standalone** build, which is the one most people
want. The **hosted** build shows pictures drawn by a server you run.

| | Standalone | Hosted |
|---|---|---|
| Needs | Wi-Fi | Wi-Fi and a server running Docker |
| Who draws the picture | The board, following the original's layout rules | The original project's own code, so it matches exactly |
| Where the birds come from | BirdWeather, by postal code or station | Anything the original supports, including your own station |
| Settings | A page on the frame | A page on the server |
| Updates | Signed, from this project's site | From your server |
| Extras | | A website with stats and recordings |

To run the server, see [Hosted build](docs/hosted.md).

## Documentation

| Page | What it covers |
|---|---|
| [Owner's guide](docs/owners-guide.md) | Settings, artwork, mat, battery, updates |
| [Integrations](docs/integrations.md) | Settings API, status reports, Prometheus |
| [Development](docs/development.md) | Building, artwork packs, testing, releases |
| [Hosted build](docs/hosted.md) | The server, its website and the frame's protocol |
| [Printed back cover](docs/printed-back.md) | Printing and assembly |

## What's in the repo

| Folder | Contents |
|---|---|
| `firmware/` | The code on the board, for both builds |
| `server/` | The server for the hosted build. Its image also builds the artwork. |
| `tools/` | Artwork builder, bench tool, release tool and tests |
| `hardware/` | The printed back cover and the script that generates it |
| `site-src/` | The web installer page |

## License

[CC BY-NC-SA 4.0](LICENSE), the same as AvianVisitors and its artwork. The
artwork packs are made from that artwork, so the same terms apply to them.

The panel's startup sequence follows the T133A01 driver in Seeed_GFX.
`stb_image.h` is public domain.
