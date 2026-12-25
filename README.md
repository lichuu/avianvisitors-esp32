# AvianVisitors frame on a XIAO ESP32-S3

A port of the [AvianVisitors](https://github.com/Twarner491/AvianVisitors) e-ink
frame from a Raspberry Pi + Inky Impression to a Seeed XIAO ESP32-S3 on the
ePaper Display Board EE02 with the 13.3" Spectra 6 panel (1200x1600, the same
glass as the original).

![preview](preview.png)

Upstream's frame Pi renders the collage in headless Chromium and drives the
panel. An ESP32 cannot run a browser, so there are two builds of this frame:

| | Standalone | Hosted |
|---|---|---|
| Needs | Wi-Fi only | Wi-Fi and the render host in `server/` |
| Collage | Composed on the board from an asset pack in flash, with upstream's sizing and packing rules | Upstream's own code in a container; pixel-identical to upstream |
| Bird source | BirdWeather, by postal code or station | Anything upstream supports, including your own station |
| Setup | A page the frame serves on its own Wi-Fi network | The host's web page; Wi-Fi in `config.h` |
| Updates | Signed, over Wi-Fi from this repo's Pages site | Over Wi-Fi from the host |

Both keep upstream's refresh rules: redraw only when the birds change or a
daily heal is due, never in quiet hours, and keep the last picture through any
failure.

## Standalone

Build the asset pack once (it needs the render image for upstream's frontend
and Chromium), then flash the firmware and the pack:

```bash
docker build -t avian-birdframe server
docker run --rm --shm-size 1g -v "$PWD/tools:/tools:ro" -v "$PWD/firmware:/out" \
    avian-birdframe python /tools/build_pack.py /out/assets.bin --more /tools/more_birds.txt

cd firmware
uvx platformio run -e standalone -t upload
uvx platformio run -e standalone -t uploadassets
```

`build_pack.py --title/--subtitle` change the title; `--no-flight` halves the
pack. It needs the 16 MB flash of the XIAO ESP32-S3 Plus.

### Illustration bundles

The built-in art is upstream's 333 birds of western North America, and `--more`
adds the 64 birds in `tools/more_birds.txt`: the ones heard most across the rest
of the United States, from upstream's set for the whole country, which is too
large to carry whole. Together they cover 99.6% of what BirdWeather's stations
there hear. `--bundle` draws a set from [avianvisitors.com/bundles](https://avianvisitors.com/bundles)
(copy its ID from the page):

```bash
docker run --rm --shm-size 1g -v "$PWD/tools:/tools:ro" -v "$PWD/firmware:/out" \
    avian-birdframe python /tools/build_pack.py /out/assets.bin --bundle <BUNDLE_ID>
```

Upstream's own installer downloads the set and checks every file against the
catalog. The set's birds are drawn in its art; a bird it lacks keeps the
built-in art, because most sets are a region's additions and hold none of the
built-in birds. Repeat `--bundle` for several regions of one style, and
`--bundle-cache DIR` keeps the downloads between builds.

The frame has 11.4 MB of flash for art and the built-in pack uses 10.9 MB, so
the builder refuses a pack that will not fit. The small regional sets (20 to
54 birds) fit beside upstream's 333; the large ones need `--no-flight`.

Bundles carry their own licences (CC BY-NC-SA 4.0 for every set today): the
builder prints the credit line to pass on with the frame.

A frame's owner can change the art without a cable. Each release builds a
pack for every set in upstream's catalog (`tools/build_sets.py`) and lists
them in the update feed; "Artwork" under More options on the setup page picks
one, and the frame downloads it at its next wake and keeps to it through later
updates. A small set joins the built-in birds (in the Holiday style, that
style's own base set); a set of a hundred birds or more is a region of its own
and its pack holds those birds alone, without flight poses where that is what
it takes to fit. A set that will not fit is left off the list.

From December 18 to 31 a frame with the built-in art wears Santa hats: it
fetches upstream's Holiday Woodblock set by itself, and the usual art again on
New Year's Day. The 64 extra birds are in that pack too, without hats. "Holiday
artwork" on the setup page picks another holiday set or turns this off.

A frame that has made no choice takes the feed's built-in pack. To change what
that is, set the repository variable `PACK_BUNDLES` to bundle IDs and the
release workflow builds it with them.

On first power-up the panel shows instructions and the frame becomes a Wi-Fi
network called **Avian Frame**. Join it from a phone, pick the home network,
enter a postal code, and save. The KEY1 button (under the press-tab marked
REFRESH on the printed back) checks for birds at once; held for three seconds, or held while
powering up, it brings the setup page back.

A short press also wakes the frame for a few minutes, and plugging a cable in
for half an hour. It installs an update first if there is one, and says so on
the picture. Once the picture has changed, the same page is on the home network at
**http://avian-frame.local/**, with the battery, the version and a button to
check for updates. If a phone does not know that name, use the address the
router lists for `avian-frame`. The frame answers for three minutes, or five
after the last visit (on a cable, until the half hour is up), then goes back to
sleep. Neither page shows the saved
Wi-Fi password, and at home it turns away requests from other web sites.

A small line under the collage says when it was drawn ("as of Nov 27, 3:12
pm"). If the frame cannot reach its Wi-Fi or BirdWeather for three days it
redraws the same picture once with a note saying so, and drops the note as soon
as it is back. After a press of the button it says so at once. The time zone for quiet hours and that date is worked out from the
postal code's state in the US and from the connection's location elsewhere;
More options on the setup page overrides it.

A bird never heard there before sparkles for a week: a few small glints stand
round it. It gets a place on the picture even if it called only a few times
(three calls, since one or two are often a mistake). The frame starts its list
of known birds from BirdWeather's records for the station or the area.

On New Year's Day the picture looks back: the twelve birds heard most in the
year, under the headline "A Year in Birds", with the year's totals below.

By default the picture is laid out inside the window of the mat in an A4
frame. A mat sold for A5 has a window a little smaller than that: the one this
was measured on is 140.5 x 202.5 mm. "The frame has its mat in" under More
options turns that off and draws to the panel's edges.

"Picture size" under More options makes the collage larger or smaller, from 70
to 120%. However large, it stays clear of the mat.

If the picture sits off-centre in the mat's window, "Centre the picture in the
mat" under More options lines it up. "Draw the rulers on the frame" puts a
numbered ruler across the panel and another down it; read the number where
each edge of the mat crosses a ruler (one unit is 10 px, 1.7 mm), type the
four into the page and save. The collage is then centred in that window, and
made smaller if the window is smaller than that one. The first picture after
that has a thin line round it, which should sit evenly just inside the mat;
the next redraw drops it. Set "The picture is upside down" first: the rulers
are drawn the way up the picture will be.

The pack holds upstream's illustrations at 320 px, their packing silhouettes,
and every name label as upstream's frontend draws it, captured at three sizes.
Where a tight curve runs a name's letters together, the builder captures it
again at a slightly different size. `tools/render_host.cpp` runs the board's renderer on a PC:

```bash
g++ -O2 -std=c++17 -Ifirmware/lib/collage tools/render_host.cpp firmware/lib/collage/collage.cpp -o render_host
./render_host firmware/assets.bin frame.bin "Cyanocitta cristata=40" "Poecile atricapillus=25"
```

### Changing the picture from a program

While the frame's page is up on the home network, so is `/api/settings`. `GET`
returns how the picture is drawn, the version and the battery; `POST` changes
what it is given, and the frame draws the picture again:

```bash
curl http://avian-frame.local/api/settings
curl http://avian-frame.local/api/settings -H 'Content-Type: application/json' -d '{"size": 110}'
```

| Key | |
| --- | --- |
| `size` | percent, 70 to 120 |
| `names` | the birds' names, `true` or `false` |
| `eyebrow` | the small first line of the title, `true` or `false` |
| `mat` | `[left, right, top, bottom]` on the rulers, or `null` |
| `prometheus` | where the battery's level goes (below), or `""` |
| `reports` | the report address (below), or `""` |

The rest of the time the frame is asleep and cannot be reached. One that sends
reports picks changes up with its next one: leave them on the render host's
settings port, and `/debug` shows them until the frame has made them. Reports
come after every wake that goes online: with the usual settings, about every
half hour in the day.

```bash
curl http://HOST:8098/api/frame -H 'Content-Type: application/json' -d '{"size": 110}'
```

With several frames reporting there, add `"device"`, the name `/debug` gives it.

### Releases and updates over Wi-Fi

Tagging `vX.Y.Z` runs the release workflow: it builds the asset packs and the
firmware, signs an update manifest, attaches everything to a GitHub release,
and redeploys the Pages site. A pack takes up to 40 minutes to draw, so the
workflow keeps those of the last release that nothing has changed for
(`recipes.json` in a release says what its packs were made from). The site has
two jobs:

- a web installer: plug a frame in, click install, and Chrome or Edge writes
  the firmware and artwork in one go;
- `ota/`, the feed frames poll. About every half hour in the day, and whenever its
  button is pressed or a cable goes in, a frame fetches `manifest.json`,
  checks its signature against the key in `firmware/include/update_config.h`,
  and installs whatever is newer. An unreachable site changes nothing.

`tools/publish.py init --url https://USER.github.io/REPO/ota` creates the
signing key in `~/.config/avian-frame/` and writes `update_config.h`; the
workflow needs the same key as the `UPDATE_SIGNING_KEY` secret. Back the key
up: without it, frames in the field can only be updated over USB. Delete
`update_config.h` for a frame that never checks.

A new version is on trial until it has been online, been able to reach the feed
again, and slept and woken three times, a few minutes in all. If it crashes or
hangs before that, the board goes back to the version it had. Once it has
passed, the frame's page is up for three minutes, as after a press.

There is room for one asset pack, so an artwork update replaces it in place; a
frame interrupted mid-download keeps its picture and fetches the pack again at
its next wake.

### On the bench

`-e bench` builds the same frame for a desk: it takes commands over USB
instead of sleeping, runs with or without a panel, and keeps a copy of
whatever it would have put on the glass. `tools/bench.py` drives it and saves
that copy as a PNG, so the whole frame can be tested from a PC.

```bash
cd firmware
uvx platformio run -e bench -t upload -t uploadassets --upload-port /dev/ttyACM0
cd ..
uv run --with pyserial --with pillow tools/bench.py status
uv run --with pyserial --with pillow tools/bench.py run shot frame.png      # a real refresh over Wi-Fi
uv run --with pyserial --with pillow tools/bench.py "birds Cyanocitta cristata=40;Corvus brachyrhynchos=22" shot demo.png
uv run --with pyserial --with pillow tools/bench.py "panel on" probe        # with a panel attached
```

`help` lists the commands: settings, the setup page, a network check, a panel
probe, setting the clock to try the redraw schedule, and a real deep sleep.
Never put the bench build on a frame that is going on a wall.

To follow a frame without a cable, give it a report address: "Send status
reports to" under More options, like `https://your-host/report`. After a wake
that goes online (and after an update) it posts what it did, its battery,
signal and firmware to the render host, which lists the reports on its settings
port at `/debug`.

Reports carry no network name, password, station or location, and the server
keeps only the fields it knows. Its answer can only change how the picture is
drawn. Without an address a frame never sends one.

### Battery level in Prometheus

To graph the battery, give the frame the address of your own Prometheus: "Send
the battery level to Prometheus" under More options, like
`http://192.168.1.20:9090`. The frame is asleep nearly all the time, so it
cannot be scraped. It pushes instead, with Prometheus remote write, each time
it goes online: about every half hour in the day, and when a cable goes in or
comes out. It is empty to begin with, and the frame then sends nothing.

| Metric | |
| --- | --- |
| `avian_frame_battery_percent` | the level on the picture |
| `avian_frame_battery_volts` | |
| `avian_frame_charging` | 1 on a charger, otherwise 0 |
| `avian_frame_wifi_dbm` | signal strength |

All have `job="avian-frame"` and the frame's hardware address as `instance`.

- Prometheus takes remote writes only when started with
  `--web.enable-remote-write-receiver`. VictoriaMetrics always does.
- The frame adds `/api/v1/write` to an address with no path. For a server that
  uses another path, give the whole address.
- Readings are further apart than Prometheus looks back by default, so ask for
  `last_over_time(avian_frame_battery_percent[1h])`.
- An `https` address works, but its certificate is not checked: do not put a
  password in it.

A server that does not answer five times in a row is then tried once a day, so a
frame that has moved house does not spend its battery on it. Pressing the button
or plugging the cable in tries it at once. The same goes for the report address.

### Charging

The picture carries a tiny battery in its bottom right corner. On a charger it
becomes a large one, with the level and about how many hours are left; it is
redrawn when the cable goes in, every ten points, at 80%, when the battery is
full and when the cable comes out.

At 80% it says to unplug the cable: a pouch battery lasts longest if it is not
kept full. The frame cannot stop the charger itself, so one left plugged in
goes on towards 100%.

The EE02 board connects neither USB power nor the charger's status to the
ESP32, so a cable cannot wake the frame. It reads the battery's voltage once a
minute instead, with the radio off, and looks for the step that charging makes
(`firmware/lib/charge`, tested by `tools/charge_test.cpp`). The bench command
`watch 120` prints the voltage every second, to see that step on a real battery.

The board charges at about 300 mA, and its charger stops after about eight
hours whether or not the battery is full. A large battery takes several goes:
the picture says when to unplug the cable and plug it in again.

### How often it redraws

A redraw flickers for about half a minute, so the setup page lets the owner
choose: whenever the birds change; when they change but at least a few hours
apart (the default, three hours); three times a day; or once a day. The button
on the back always redraws at once. In the day the frame still goes online every half
hour ("Look for new birds every" on the setup page), for updates and for changes
left for it. At night and on a low battery it sleeps until a redraw is allowed.

## Hosted

### Render host

```bash
cd server
docker compose up -d --build
```

The container listens on two ports:

- **8098, settings.** Open `http://HOST:8098/` and pick where the birds come
  from. The page edits upstream's `config.toml` (kept in the
  `birdframe-config` volume), shows what the panel will draw, and re-renders
  on save. It has no login, so keep this port on your LAN.
- **8099, the frame and the website.** Everything here is read-only, so it is
  the one to publish (a reverse proxy or tunnel to `HOST:8099`) when the frame
  lives on another network. The frame fetches its picture from it, and a
  browser gets upstream's website.

The upstream commit is pinned by `AVIAN_REF` in the Dockerfile.

### Website

The website is upstream's frontend, unmodified, from the pinned checkout: the
collage, stats, atlas of stamps, and a postcard with recordings for each bird.

Upstream's site reads a BirdNET-Pi's detections through PHP endpoints. There
is no BirdNET-Pi and no PHP here. `server/website.py` keeps its own table of
detections, filled from BirdWeather's public API for the station or ZIP area
the frame draws, and returns the same JSON those endpoints do
(`birdnet-api.php`, `wiki.php`, `cutout.php`, `recording.php`).

- It reads the last 7 days at first start, then keeps up every
  `CHECK_SECONDS`. Detections older than `SITE_RETAIN_DAYS` (90) are dropped,
  except each species' first and best, so the life list keeps its dates.
- Species descriptions come from BirdWeather's copy of the Wikipedia summary.
- Recordings are relayed from BirdWeather. Some stations upload clips that
  peak near -66 dB, which play as silence, so quiet clips are scaled up to a
  normal level on the way through.
- Upstream's admin menu is hidden and none of its endpoints exist.

An earlier rebuild of the site in Svelte with UI SDK is on the `svelte-site`
branch.

Upstream lays the collage out for an A5 mat. This host defaults to a bare
panel instead (`opening = 0.95`, collage at 90% of its width, shot at 3x);
the Panel sliders bring the mat back.

### Firmware

```bash
cd firmware
cp include/config.example.h include/config.h   # Wi-Fi and the host URL
uvx platformio run -e hosted -t upload         # first flash, over USB
```

### Updates over Wi-Fi

```bash
uvx platformio run -e ota -t upload --upload-port http://HOST:8098
```

This publishes the build to the host (the settings page's Firmware section
does the same, as does dropping a `firmware.bin` into the data volume). A
sleeping frame has its radio off and cannot be reached, so it installs the
build when it next wakes: within one poll interval, or at once if you press
its reset button. Each build is tried once; a build that cannot join Wi-Fi
needs a USB flash to recover.

## Printed back

`hardware/build_backing.py` builds the back cover with
[SolidCraft](https://github.com/tangency-labs/solidcraft): a cover for the A4
FLYJOE oak frame upstream's backing fits. The frame's own MDF back is left
out, because the rivets of its clips and hangers bear on the back of the
display: a 1 mm printed sheet (`backing-sheet.3mf`, both halves on one bed)
lies on the glass, rim down, and ribs on the lid reach into the recess
and hold it there once the lid is screwed on. If the stack is a little loose
in your frame, run a strip of tape along the ribs. The lid has posts the driver
board screws to (with
the M2 screws it comes with), a battery pocket, a seat for a USB-C panel
socket, and press-tabs over the board's side-push buttons. Every dimension is
a number at the top of the script; it writes `backing.sc`, two `.3mf` halves and
`backing.step`. Print in PETG, back face down, no supports. The halves key
together at the seam: press them together on a table before the lid goes on.
Eight screws hold the lid: each half has two at its end and one in each side.
The battery stands beside the board with its lead end towards the board's
battery socket (the lead is short), and the USB cable runs from the socket up
past the board's switch end, across above the press-tabs and back down into
the plug. With the battery to one side the frame does not balance on its
centre line, so the wall screw hangs in a row of notches: use the one that
levels it.

The cover comes two ways. The plain one is closed over the board's power
switch: set the switch to ON (away from the reset button) before the board goes
in, and unplug the battery to turn the frame off. `build_backing.py --slider`
builds the other, with a printed slider in the back that works the switch:
print `backing-bottom-slider.3mf` in place of `backing-bottom.3mf`, with
`backing-labels-slider.3mf` for its words. The slider has been fitted on a
test piece but not yet tried on a switch with its lever whole.

`backing-slider.3mf` is that slider. Print it standing on the
knob's far end (the end away from the fork), no supports. From inside, lower
its knob into the end of its window nearest the reset tab, where the tabs pass
notches in the lip, and slide it away from the tab. Set the board's switch to
ON (away from the reset button), push the slider the same way as far as it
goes, and lay the board on its posts: the lever drops into the fork, whose
lead-in steers the slider onto it. From then on the slider is held in its
window. The lip stops it lifting off the lever. It has its own stops just past
the switch's: towards ON the knob meets the window's end, and towards OFF a
finger on the slider meets the end of the board. A hard push lands on those and
not on the switch, and the slider cannot get back to the notches. The stops
assume the switch travels 2.0 mm (`SWITCH_TRAVEL`). The knob sits just inside
the back face, so the frame still hangs flat; a fingertip settles into
the valley across it and pushes against either slope.

REFRESH and RESET are sunk 0.6 mm into the back face, under the pressing end
of each tab (and ON and OFF by the slider, on the cover that has one). `backing-labels.3mf` is the letters, in
place: for lettering in a second colour, load it together with
`backing-bottom.3mf` as one object with two parts and give it the other
filament. Without it the words print as hollows.

The bare panel is smaller than the recess (upstream's Inky sits on a board the
size of it), so the sheet centres it: the sheet fills the recess, and a 0.6 mm
rim round its edge makes a shallow pocket the glass lies in. The glass stands
on the rim's two bottom lengths, either side of the ribbon. Only the sheet's
edge does anything, so it is a frame 32 mm wide, open in the middle, and its
two U-shaped halves nest on one 256 mm bed: `backing-sheet.3mf` has them
placed, so slice it without re-arranging. They print back face down, rim up;
lay them over the glass rim down. Their
sizes come from the slack measured round the glass in one frame (`SLACK_DOWN`,
`SLACK_ACROSS`): check yours. The
picture area is not centred on the glass, so with the mat layout the firmware
centres the picture on the mat's window as measured in one finished frame
(`behindMat` in `collage.h`). The setup page's rulers measure where yours is.

The frame hangs from the keyhole in the lid, so the lid is screwed to the
frame rather than glued: four #4 x 3/4" flat-head (or M3 x 20 countersunk)
wood screws, two through each half along the top and bottom edges, where the
wood is wide enough for them to miss the groove in the recess wall. Put the
lid on, mark through the holes, and drill 2 mm pilot holes about 10 mm deep.
The heads sit flush with the back.

## Flashing

Either build sleeps between polls, so its USB port is usually gone: hold BOOT
while plugging it in to flash again. Switching builds is just flashing the
other one; saved settings survive.

## Hosted protocol

`GET /meta?fw=<running md5>` returns `key=value` lines: `sig` (upstream's
change signature, extended with the look settings), `crc` and `size` of the
frame, `now`, `quiet`, `heal_hours`, `rotate`, `poll`, and `fw` when a build is
published. `GET /frame.bin?sig=…` returns 960000 bytes: 1200x1600 controller
colour codes, row-major from the top-left, two pixels per byte, left pixel in
the high nibble. `GET /firmware.bin` returns the published build.

## License

This port is CC-BY-NC-SA-4.0, as AvianVisitors and its artwork are: see
[LICENSE](LICENSE). The container fetches them
at build time, and the asset pack is derived from that artwork, so the same
terms apply to it. The panel init sequence follows Seeed_GFX's T133A01
driver. `stb_image.h` is public domain.
