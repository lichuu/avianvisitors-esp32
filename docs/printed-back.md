# Printed back cover

A 3D-printed cover for the A4 FLYJOE oak frame, the same frame the original
project's back cover fits. It holds the panel, the board, the battery and a USB-C
socket, and has press-tabs for the board's buttons.

- [What to print](#what-to-print)
- [Other parts](#other-parts)
- [Assembly](#assembly)
- [Power switch slider](#power-switch-slider)
- [Changing the design](#changing-the-design)

## What to print

Print in PETG without supports. All files are in `hardware/`.

| File | What it is | How to print it |
|---|---|---|
| `backing-top.3mf`, `backing-bottom.3mf` | The two halves of the lid | Back face down |
| `backing-sheet.3mf` | The sheet that holds the panel, in two halves | Back face down, rim up. Both halves fit on one 256 mm bed, so don't re-arrange them. |
| `backing-labels.3mf` | Optional: the words REFRESH and RESET in a second colour | Load it with `backing-bottom.3mf` as one object with two parts, and give it the other filament |

Without the labels file, the words print as hollows 0.6 mm deep.

This cover hides the board's power switch, so you turn the frame off by
unplugging the battery. To have a switch on the outside, see
[Power switch slider](#power-switch-slider).

## Other parts

- Eight wood screws: #4 x 3/4" flat-head or M3 x 20 countersunk
- The M2 screws that come with the driver board
- A USB-C panel-mount extension with a side-bend plug. The cover is made for one
  with a 25 x 8 mm flange, 34.5 mm long.

## Assembly

1. **Remove the frame's MDF back.** You won't need it. Its rivets would press on
   the back of the display.
2. **Lay the printed sheet over the panel**, rim down. The rim centres the glass
   in the frame, and the glass stands on the rim's two lower lengths, either
   side of the ribbon.
3. **Set the board's power switch to ON**, away from the reset button. You can't
   reach it later.
4. **Screw the board to the posts on the lid.**
5. **Fit the battery beside the board**, with its lead towards the board's
   battery socket. The lead is short.
6. **Run the USB cable** from the panel socket up past the switch end of the
   board, across above the press-tabs, and back down to the board's USB port.
7. **Press the two halves of the lid together** on a table. They key together at
   the seam.
8. **Put the lid on and mark the screw holes.** Each half has two holes at its
   end and one in each side. Drill 2 mm pilot holes about 10 mm deep, then screw
   the lid on. The heads sit flush.
9. **Hang the frame.** The battery makes one side heavier, so the lid has a row
   of notches for the wall screw. Use the one that levels the frame.

If the panel is a little loose, run a strip of tape along the lid's ribs, which
press on the sheet.

If the picture isn't centred in the mat, you can
[fix that in the settings](owners-guide.md#lining-up-the-picture-with-the-mat).

## Power switch slider

This version has a slider in the back that works the board's switch. It has been
fitted on a test piece, but **not yet tried on an undamaged switch**.

Print these:

- `backing-bottom-slider.3mf` instead of `backing-bottom.3mf`
- `backing-labels-slider.3mf` instead of `backing-labels.3mf`
- `backing-slider.3mf`, the slider itself. Stand it on the far end of the knob,
  away from the fork.

Fit the slider before the board:

1. From inside the lid, lower the knob into the end of its window nearest the
   reset tab. Its tabs pass through notches there.
2. Slide it away from the reset tab, as far as it goes.
3. Check that the board's switch is ON, away from the reset button.
4. Lay the board on its posts. The switch's lever drops into the slider's fork.

The board then keeps the slider from coming out. The slider has its own stops
just past the switch's, so a hard push doesn't strain the switch. They assume
the switch travels 2.0 mm (`SWITCH_TRAVEL` in the script). The knob sits just
inside the back face, so the frame still hangs flat.

## Changing the design

`hardware/build_backing.py` generates the parts with
[SolidCraft](https://github.com/tangency-labs/solidcraft). Every dimension is a
number at the top of the script.

```bash
hardware/build_backing.py                  # the plain cover
hardware/build_backing.py --slider         # the cover with the slider
hardware/build_backing.py --test           # one corner, to check the fit
hardware/build_backing.py --test=board     # only the area around the board
hardware/build_backing.py --test=switch    # only the switch and slider
hardware/build_backing.py --test=usb       # only the USB socket
```

**Check your frame's fit before printing.** The sheet is sized from the gap
measured around the glass in one frame (`SLACK_DOWN` and `SLACK_ACROSS`). Yours
may differ.

Three design details to know before changing anything:

- The bare panel is smaller than the frame's recess. The original's display sits
  on a board that fills it. Here the sheet fills the recess, and its 0.6 mm rim
  forms a shallow pocket for the glass.
- The picture area isn't centred on the glass, so the firmware shifts the
  picture to the middle of the mat's window (`behindMat` in `collage.h`).
- The frame hangs from the lid, so the lid is screwed on rather than glued. The
  screws go where the wood is wide enough to miss the groove inside the recess.
