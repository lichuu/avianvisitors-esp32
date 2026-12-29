# Owner's guide

For a frame running the standalone build. To set one up for the first time, see
the [README](../README.md#set-it-up).

- [Changing the settings](#changing-the-settings)
- [What's on the picture](#whats-on-the-picture)
- [How often it redraws](#how-often-it-redraws)
- [Artwork](#artwork)
- [Lining up the picture with the mat](#lining-up-the-picture-with-the-mat)
- [Battery and charging](#battery-and-charging)
- [Updates](#updates)

## Changing the settings

The frame sleeps nearly all the time, so you have to wake it first. There are
two ways to reach its settings.

**On your home Wi-Fi.** Press REFRESH and wait for the picture to change. Then
open <http://avian-frame.local/>. If your phone can't find that name, use the
address your router lists for `avian-frame`.

The page also shows the battery level and the version, and has a button to check
for updates. How long it stays up depends on how you woke the frame:

- After a press: three minutes, or five minutes after your last visit.
- After plugging in a cable: at least half an hour.

**On the frame's own Wi-Fi.** Hold REFRESH for three seconds, or hold it while
the frame powers up. Join the **Avian Frame** network and the setup page opens.
Use this when the home Wi-Fi has changed.

Neither page shows the saved Wi-Fi password.

## What's on the picture

**Date line.** Small text under the collage says when it was drawn, such as "as
of Nov 27, 3:12 pm". If the frame can't reach the Wi-Fi or BirdWeather for three
days, it redraws the same birds with a note saying so. If you press REFRESH
while it is offline, it tells you right away.

**New birds.** A bird that has never been heard there before has small glints
around it for a week. It needs three calls to count, because one or two are
often a mistake. The list of known birds starts from BirdWeather's records for
your station or area.

**A Year in Birds.** On New Year's Day the frame shows the twelve birds heard
most in the past year, with the year's totals.

**Size.** "Picture size" makes the collage smaller or larger, from 70% to 120%.
It always stays clear of the mat.

**Time zone.** The frame works it out from your postal code in the US, and from
your internet connection elsewhere. You can set it yourself under More options.

## How often it redraws

Each redraw flickers for about half a minute, so you can choose how often it
happens:

- whenever the birds change
- when they change, but at least a few hours apart (the default, three hours)
- three times a day: 7 am, noon and 6 pm
- once a day, at an hour you pick

Pressing REFRESH always redraws right away.

Between redraws the frame still goes online every half hour during the day, to
look for updates and for [changes left for it](integrations.md#changing-a-sleeping-frame).
"Look for new birds every" changes that interval. At night, or when the battery
is low, it sleeps until the next redraw is allowed.

You can also set quiet hours under More options. The frame doesn't redraw during
them. They are off by default.

## Artwork

A new frame has 397 birds in a Japanese woodblock style: the original project's
333 birds of western North America, plus the 64 heard most across the rest of
the United States. Together they cover 99.6% of what BirdWeather's US stations
hear.

To use another set, pick one from "Artwork" under More options. The frame
downloads it the next time it wakes and keeps it through later updates.

- **Small sets** add a region's birds to the built-in ones.
- **Large sets** (100 birds or more) replace them, so the frame shows only that
  region's birds. Some leave out the flying poses to fit.

You can preview the sets at
[avianvisitors.com/bundles](https://avianvisitors.com/bundles). Sets that don't
fit on the frame aren't offered.

**Holidays.** From December 18 to 31, a frame with the built-in artwork puts
Santa hats on its birds, except the 64 extra ones. The usual artwork comes back
on New Year's Day. "Holiday artwork" picks a different holiday set or turns this off.

## Lining up the picture with the mat

The picture is laid out for an A4 frame with an A5 mat. The mat it was measured
on has a window of 140.5 x 202.5 mm, slightly smaller than A5. Without a mat,
untick "The frame has its mat in" and the picture uses the whole panel.

If the picture is off-centre in the mat, open More options and:

1. If the picture is upside down, tick "The picture is upside down" and save.
   Do this first, because the rulers follow it.
2. Click "Draw the rulers on the frame". Two numbered rulers appear on the
   panel, one across and one down.
3. Read the number where each edge of the mat crosses a ruler. One unit is
   1.7 mm, and halves are fine.
4. Type in the four numbers and save.

The next picture has a thin line around it, which should sit evenly just inside
the mat. The line disappears at the redraw after that. If the window is smaller
than expected, the collage shrinks to fit.

## Battery and charging

The tiny battery in the bottom right corner of the picture shows the level. On a
charger it becomes a large one, with the level and roughly how many hours are
left. For a good estimate, enter your battery's size under More options.

- **Unplug it at 80%.** The picture tells you when. A pouch battery lasts
  longest if it isn't kept full. The frame can't stop the charger, so if you
  leave it plugged in, it carries on towards 100%.
- **A large battery takes several goes.** The board charges slowly (about
  300 mA) and its charger stops after about eight hours, full or not. The
  picture tells you when to unplug the cable and plug it in again.
- **It can take half an hour to notice the cable.** The board has no way to
  sense USB power, so the frame checks the battery's voltage every half hour.
  Press REFRESH after plugging it in and it notices at once.

## Updates

The frame looks for updates about every half hour during the day, and whenever
you press REFRESH or plug it in. It installs only updates signed by this
project. If you are at the frame, the picture says an update is being installed.

A new version is on trial for its first few minutes. If it crashes or hangs, the
frame goes back to the version it had. Pressing RESET during the trial does the
same, so leave the frame alone until its settings page comes up,
which means the trial has passed.

If a download is interrupted, the frame keeps its picture and tries again the
next time it wakes.
