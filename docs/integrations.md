# Integrations

Ways to control and monitor a standalone frame from other software. All of them
are optional. Until you enter an address, the frame sends no reports or metrics.

- [Settings API](#settings-api)
- [Changing a sleeping frame](#changing-a-sleeping-frame)
- [Status reports](#status-reports)
- [Battery level in Prometheus](#battery-level-in-prometheus)
- [When a server stops answering](#when-a-server-stops-answering)

## Settings API

The API is available while the frame's settings page is up on the home network:
after a press of REFRESH, after plugging in a cable, or after an update.

```bash
# Read the settings, version and battery level
curl http://avian-frame.local/api/settings

# Change a setting; the frame then redraws
curl http://avian-frame.local/api/settings \
    -H 'Content-Type: application/json' -d '{"size": 110}'
```

| Key | Value |
|---|---|
| `size` | Picture size in percent, 70 to 120 |
| `names` | Show the birds' names: `true` or `false` |
| `eyebrow` | Show the small line above the title: `true` or `false` |
| `mat` | The mat's edges on the rulers, `[left, right, top, bottom]`, or `null` for the default |
| `prometheus` | Where to send the battery level, or `""` for nowhere |
| `reports` | Where to send status reports, or `""` for nowhere |

The frame turns away requests that come from other websites.

## Changing a sleeping frame

A sleeping frame can't be reached. If it sends [status reports](#status-reports)
to a render host, you can leave a change there, and the frame picks it up with
its next report. With the usual settings that is about every half hour during
the day.

```bash
curl http://HOST:8098/api/frame \
    -H 'Content-Type: application/json' -d '{"size": 110}'
```

- Only the picture can be changed this way: `size`, `names`, `eyebrow` and `mat`.
- If several frames report to the same host, add `"device"` with the name shown
  at `/debug`.
- `/debug` lists the change until the frame has made it.

## Status reports

Reports let you follow a frame without a cable. Under More options, set "Send
status reports to" to your [render host](hosted.md)'s report address, such as
`https://your-host/report`.

The frame posts a report each time it goes online: what it did, its battery
level, signal strength and firmware. The host lists them at
`http://HOST:8098/debug`.

Reports never contain the network name, password, station or location, and the
host drops any field it doesn't know. The host's reply can only change how the
picture is drawn.

## Battery level in Prometheus

Under More options, set "Send the battery level to Prometheus" to your server's
address, such as `http://192.168.1.20:9090`.

Prometheus normally fetches metrics itself, but it can't reach a sleeping frame.
The frame pushes them instead, using remote write. It does so each time it goes
online, and when a cable goes in or comes out.

| Metric | Meaning |
|---|---|
| `avian_frame_battery_percent` | The level shown on the picture |
| `avian_frame_battery_volts` | Battery voltage |
| `avian_frame_charging` | 1 on a charger, otherwise 0 |
| `avian_frame_wifi_dbm` | Signal strength |

Every metric has `job="avian-frame"`, and `instance` is the frame's hardware
address.

Setup notes:

- Start Prometheus with `--web.enable-remote-write-receiver`. VictoriaMetrics
  accepts remote writes without it.
- The frame adds `/api/v1/write` if the address has no path. If your server uses
  another path, enter the whole address.
- Readings are further apart than Prometheus looks back by default, so query
  them with `last_over_time(avian_frame_battery_percent[1h])`.
- `https` works, but the frame doesn't check the certificate. Don't put a
  password in the address.

## When a server stops answering

After five failures in a row, the frame tries that server only once a day, to
save its battery. Pressing REFRESH or plugging in a cable makes it try again
right away. This applies to both reports and Prometheus.
