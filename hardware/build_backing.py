#!/usr/bin/env python3
"""Build the printed back cover for the frame with SolidCraft.

  hardware/build_backing.py        # writes backing.sc, backing-*.3mf, backing.step
  hardware/build_backing.py --latch-test   # backing-latch-test.3mf: a strip of rim with
                                           # three latches, to check the snap into the groove
  hardware/build_backing.py --test # writes backing-test-corner.3mf: one corner, to
                                   # try the fit and a press-tab cheaply

The cover is a lid over the back of an A4 FLYJOE oak frame (the one upstream's
BirdPicBacking fits). The frame's own MDF back and clips keep holding the
panel stack; the lid sits on the wood behind it and carries the driver board,
the battery and a USB-C socket. Every dimension is a number in this
file; change one and run it again.

Axes: X across the frame and Y up it, seen from the front; Z = 0 is the ledge
the plexiglass rests on, and the back of the frame is towards -Z. All mm.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

# --- the frame (measured) ---------------------------------------------------
REBATE_W, REBATE_H = 215.9, 298.45   # recess the stack sits in (tape measure)
REBATE_D = 10.5                      # ledge to the back of the wood (calipers)
FRAME_T = 15.0                       # front face to the back of the wood
# A groove runs all round the recess wall; the MDF's clip tips sit in it.
# Measured from the front face with the frame face down, and its depth into the wood.
GROOVE_START, GROOVE_END, GROOVE_DEPTH = 9.3, 12.3, 3.0
WOOD = 11.0                          # wood outside the recess: looks only
FRONT_T = 1.6                        # plexiglass and mat together (1.5 to 1.75)
MDF_T = 3.6                          # the frame's own back (calipers); its clips stand 2.6 mm above it

# --- the panel (Seeed's T133A01 drawing) ---------------------------------------
PANEL_W, PANEL_H, PANEL_T = 208.8, 284.7, 0.85
AA_W, AA_H, AA_TOP = 202.8, 270.4, 3.0   # picture area; 3 mm border at the top and sides
FPC_X, FPC_W, FPC_LEN = 40.24, 134.0, 29.75  # ribbon: start from the left edge, width (approx), length
FPC_TAIL = 30.5                      # the ribbon's connector end
# The panel sits at the top of the recess so the ribbon has room to fold at the bottom.
PANEL_UP = (REBATE_H - PANEL_H) / 2 - 0.5

# --- the cover (outline and depths from upstream's BirdPicBacking) ---------------
COVER_W, COVER_H, COVER_D = 231.0, 317.6, 10.0
WALL = 3.0                           # back wall
CORNER_R, CHAMFER = 12.0, 2.0
SEAM_Y = 32.0                        # where the two printed halves meet
# Snap latches into the groove round the inside of the recess.
# Only the part of the groove above the MDF is free: the leg cannot pass the
# MDF's edge. The barb is centred in that part and sized to fit it.
LATCH_AT = (-57.0, 0.0, 57.0)        # along each long side; between the MDF's clips whichever way round it goes in
LATCH_T, LATCH_GAP = 1.4, 0.3        # leg thickness, leg-to-wall clearance

# --- the driver board (Seeed's EE02 KiCad file) ----------------------------------
BOARD_L, BOARD_W, BOARD_T = 80.0, 41.23, 1.6
BOARD_HOLES = ((2.47, 2.56), (38.68, 2.56), (2.47, 77.46), (38.68, 77.46))  # (across, along), 2.5 mm
BOARD_SOCKET_AT = 56.76              # ribbon socket centre, along the board from its USB end
BOARD_KEY1, BOARD_RESET, BOARD_SWITCH = 31.59, 59.59, 69.66  # along the board, on its button edge
# The buttons push sideways, out of the board's edge. Measured on the board (calipers):
PLUNGER_OUT = 1.2                    # how far a plunger tip stands past the board's edge
PLUNGER_BELOW = 2.2                  # plunger centre below the board (parts face the cover's floor)
TAB_T = 1.2                          # thickness of a press-tab's flexing tongue
# Parts face the cover's floor. The tallest part stands 5.9 off the board.
BOARD_STANDOFF = 6.9
# The XIAO's USB-C port faces the button edge (photo), so the bent plug sits off
# the board between it and the battery. The plug is 8 thick and reaches about 6.9
# below the board (hard to measure), so the floor under it is sunk instead of
# raising the board: anything up to 8.4 below the board clears.
BOARD_USB = 13.7                     # port centre, along the board from its USB end (photo)
PLUG_POCKET = 1.5                    # depth sunk into the floor under the plug
PEG_D = 2.2

# --- the battery (7565121 pouch cell) and the USB-C panel socket --------------------
BATT_L, BATT_W, BATT_T = 123.0, 65.0, 7.5
# A panel-mount extension: a 25 x 8 mm flange with two threaded M3 inserts, the
# socket in its face, and the body and cable going straight back (34.5 mm in
# all). Its other end is a side-bend plug for the board. From the listing's drawing.
USB_FLANGE_W, USB_FLANGE_H = 25.0, 8.0
USB_LEN = 34.5                       # flange face to the end of the strain relief
# Measured on the cable (calipers), except the body's width, scaled off a photo (~12):
USB_FLANGE_T = 6.5                   # flange thickness
USB_BODY_W = 12.5                    # the body behind the flange; 8 tall, flush with the flange
USB_HOLES = 15.25                    # screw spacing (the holes are slots, +/- 0.8)
USB_PANEL = 1.6                      # wall left in front of the flange; the screws clamp through it
USB_X = 85.0                         # along the bottom edge, clear of the panel's ribbon

# --- derived ---------------------------------------------------------------------
Z_FRAME_BACK = -REBATE_D
Z_COVER_BACK = Z_FRAME_BACK - COVER_D
Z_FLOOR = Z_COVER_BACK + WALL
Z_MDF_BACK = -(FRONT_T + PANEL_T + MDF_T)
PANEL_Y0 = -PANEL_H / 2 + PANEL_UP
# The board lies across the frame, ribbon socket edge down, its socket under the ribbon's tail.
TAIL_X = -PANEL_W / 2 + FPC_X + FPC_TAIL / 2
BOARD_X1 = TAIL_X + BOARD_SOCKET_AT          # the USB end, pointing towards +X
BOARD_X0 = BOARD_X1 - BOARD_L
BOARD_Y0 = PANEL_Y0 + 21.4                   # where the folded ribbon reaches, with slack
BOARD_Y1 = BOARD_Y0 + BOARD_W                # the edge with the buttons
BATT_X0, BATT_Y0 = -BATT_L / 2, BOARD_Y1 + 29.9
# The groove, as depths below the back of the wood, and what the stack leaves of it.
GROOVE_NEAR, GROOVE_FAR = FRAME_T - GROOVE_END, FRAME_T - GROOVE_START
MDF_BELOW_BACK = REBATE_D + Z_MDF_BACK
LATCH_FAR = min(GROOVE_FAR, MDF_BELOW_BACK) - 0.2     # the barb's deep end, kept off the MDF
LATCH_BARB = min(1.2, (LATCH_FAR - GROOVE_NEAR) / 2)  # reach = half its height, for 45-degree faces
LATCH_DEPTH = LATCH_FAR - LATCH_BARB                  # the barb's centre

steps = []


def step(command, **params):
    steps.append({"command": command, "params": params})


def box(name, x0, y0, z0, x1, y1, z1, body, operation="join"):
    params = dict(name=name, length=x1 - x0, width=y1 - y0, height=z1 - z0, corner=[x0, y0, z0],
                  operation=operation)
    if operation == "new":
        params["body_name"] = body
    else:
        params["targets"] = [body]
    step("solid.box", **params)


def cylinder(name, x, y, z0, z1, diameter, body, operation="join"):
    step("solid.cylinder", name=name, diameter=diameter, height=z1 - z0, base=[x, y, z0], axis="Z",
         operation=operation, targets=[body])


def reference(name, x0, y0, z0, x1, y1, z1, colour, opacity=1.0):
    box(name, x0, y0, z0, x1, y1, z1, name, "new")
    step("appearance.assign", bodies=[name], color=colour, opacity=opacity)


# --- what the cover has to fit around --------------------------------------------
reference("Frame", -REBATE_W / 2 - WOOD, -REBATE_H / 2 - WOOD, Z_FRAME_BACK,
          REBATE_W / 2 + WOOD, REBATE_H / 2 + WOOD, 0, "#c4a070")
box("Recess", -REBATE_W / 2, -REBATE_H / 2, Z_FRAME_BACK - 1, REBATE_W / 2, REBATE_H / 2, 1, "Frame", "cut")
lip = FRAME_T - REBATE_D
box("Groove", -REBATE_W / 2 - GROOVE_DEPTH, -REBATE_H / 2 - GROOVE_DEPTH, -(GROOVE_END - lip),
    REBATE_W / 2 + GROOVE_DEPTH, REBATE_H / 2 + GROOVE_DEPTH, -(GROOVE_START - lip), "Frame", "cut")
reference("Plexiglass and mat", -REBATE_W / 2 + 0.5, -REBATE_H / 2 + 0.5, -FRONT_T,
          REBATE_W / 2 - 0.5, REBATE_H / 2 - 0.5, 0, "#cfe2ec", 0.25)
reference("Panel", -PANEL_W / 2, PANEL_Y0, -FRONT_T - PANEL_T, PANEL_W / 2, PANEL_Y0 + PANEL_H, -FRONT_T, "#8a8a88")
reference("Picture area", -AA_W / 2, PANEL_Y0 + PANEL_H - AA_TOP - AA_H, -FRONT_T - 0.05,
          AA_W / 2, PANEL_Y0 + PANEL_H - AA_TOP, -FRONT_T, "#ecebdf")
reference("MDF back", -REBATE_W / 2 + 0.5, -REBATE_H / 2 + 0.5, Z_MDF_BACK,
          REBATE_W / 2 - 0.5, REBATE_H / 2 - 0.5, -FRONT_T - PANEL_T, "#7a5a3c")
reference("Driver board", BOARD_X0, BOARD_Y0, Z_FLOOR + BOARD_STANDOFF,
          BOARD_X1, BOARD_Y1, Z_FLOOR + BOARD_STANDOFF + BOARD_T, "#1f5d3a")
reference("Battery", BATT_X0, BATT_Y0, Z_FLOOR, BATT_X0 + BATT_L, BATT_Y0 + BATT_W, Z_FLOOR + BATT_T, "#b9bcc2")
USB_Z0 = Z_COVER_BACK + 1.6                  # underside of the socket; 0.4 mm short of the wood on top
USB_Y0 = -COVER_H / 2 + USB_PANEL            # the flange's face
reference("USB socket", USB_X - USB_FLANGE_W / 2, USB_Y0, USB_Z0,
          USB_X + USB_FLANGE_W / 2, USB_Y0 + USB_FLANGE_T, USB_Z0 + USB_FLANGE_H, "#222222")
box("USB socket body", USB_X - USB_BODY_W / 2, USB_Y0 + USB_FLANGE_T, USB_Z0,
    USB_X + USB_BODY_W / 2, USB_Y0 + USB_LEN, USB_Z0 + USB_FLANGE_H, "USB socket")

# --- the cover ---------------------------------------------------------------------
B = "Backing"
box("Cover blank", -COVER_W / 2, -COVER_H / 2, Z_COVER_BACK, COVER_W / 2, COVER_H / 2, Z_FRAME_BACK, B, "new")
mid = (Z_COVER_BACK + Z_FRAME_BACK) / 2
step("solid.fillet", name="Round corners", body=B, radius=CORNER_R, tangent_chain=False,
     edges=[[sx * COVER_W / 2, sy * COVER_H / 2, mid] for sx in (1, -1) for sy in (1, -1)])
step("solid.chamfer", name="Back edge chamfer", body=B, distance=CHAMFER, edges=[[0, -COVER_H / 2, Z_COVER_BACK]])
box("Cavity", -REBATE_W / 2 + 2, -REBATE_H / 2 + 2, Z_FLOOR, REBATE_W / 2 - 2, REBATE_H / 2 - 2, Z_FRAME_BACK + 1, B, "cut")

# Nothing on the cover reaches into the recess. The frame's own MDF back, with
# its six swivel clips, holds the plexiglass, mat and panel; the clips and the
# sawtooth hangers are riveted to that MDF and stand a few millimetres above
# it, so the cover has to stay clear of the whole recess.

# Latches: the frame has a groove all round the inside of its recess (the MDF's
# clip tips sit in it). A latch is a thin leg standing up from the lid's floor
# against the recess wall, with a barb that snaps into that groove. The rim is
# cut away around the leg so it can flex over its whole length.
def latch(side, y, depth):
    """side: +1 or -1 (which long side); y: along that side; depth: how far the
    groove's centre is below the back surface of the wood."""
    wall = side * REBATE_W / 2
    def xs(a, b):  # distances inward from the wall, as an ordered x range
        return sorted((wall - side * a, wall - side * b))
    zb = Z_FRAME_BACK + depth
    x0, x1 = xs(-0.5, 4.0)
    box("Latch relief", x0, y - 5, Z_FLOOR, x1, y + 5, Z_FRAME_BACK + 1, B, "cut")
    x0, x1 = xs(LATCH_GAP, LATCH_GAP + LATCH_T)
    box("Latch leg", x0, y - 4, Z_FLOOR, x1, y + 4, zb + LATCH_BARB, B)
    x0, x1 = xs(LATCH_GAP - LATCH_BARB, LATCH_GAP)
    box("Latch barb", x0, y - 4, zb - LATCH_BARB, x1, y + 4, zb + LATCH_BARB, B)
    tip = wall - side * (LATCH_GAP - LATCH_BARB)
    for z in (zb + LATCH_BARB, zb - LATCH_BARB):  # 45 degrees both ways: prints without support, and can be pulled back out
        step("solid.chamfer", name="Latch barb slope", body=B, distance=LATCH_BARB - 0.01, tangent_chain=False, edges=[[tip, y, z]])


LATCH_TEST = "--latch-test" in sys.argv
if LATCH_TEST:
    # Three latches a quarter of a millimetre apart around the computed depth.
    for y, depth in ((-40, LATCH_DEPTH - 0.25), (0, LATCH_DEPTH), (40, LATCH_DEPTH + 0.25)):
        latch(1, y, depth)
    # One, two and three dimples in the back mark which is which.
    for i, y in enumerate((-40, 0, 40)):
        for k in range(i + 1):
            cylinder("Latch marker", 100, y - 4 + 4 * k, Z_COVER_BACK - 1, Z_COVER_BACK + 0.8, 2.4, B, "cut")
else:
    for side in (1, -1):
        for y in LATCH_AT:
            latch(side, y, LATCH_DEPTH)

# Driver board: a standoff with a peg under each of its four mounting holes.
for across, along in BOARD_HOLES:
    x, y = BOARD_X1 - along, BOARD_Y1 - across
    cylinder("Board standoff", x, y, Z_FLOOR, Z_FLOOR + BOARD_STANDOFF, 6, B)
    cylinder("Board peg", x, y, Z_FLOOR + BOARD_STANDOFF, Z_FLOOR + BOARD_STANDOFF + BOARD_T + 1.4, PEG_D, B)
# Press-tabs: the buttons push sideways, so each gets a tongue cut into the back
# wall with a 45-degree wedge inside. Pressing the tongue into the back drives
# the wedge up past the plunger and pushes it in.
plunger_z = Z_FLOOR + BOARD_STANDOFF - PLUNGER_BELOW
for along in (BOARD_KEY1, BOARD_RESET):
    xc = BOARD_X1 - along
    y_tip = BOARD_Y1 + PLUNGER_OUT
    yb = y_tip + 0.3 - (plunger_z - Z_FLOOR)   # the wedge clears the plunger by 0.3 mm at rest
    yh = yb + 26                               # the tongue's hinge
    wedge_top = plunger_z + 1.5                # the slope reaches past the plunger's top
    box("Press-tab wedge", xc - 3, yb, Z_FLOOR, xc + 3, yb + 8, wedge_top, B)
    step("solid.chamfer", name="Press-tab ramp", body=B, distance=wedge_top - Z_FLOOR - 0.1, tangent_chain=False,
         edges=[[xc, yb, wedge_top]])
    # The switch bodies hang below the board as far as its edge: the foot of the
    # ramp is cut back to stay outside it, leaving only the slope that meets the plunger.
    box("Press-tab ramp relief", xc - 3.5, yb - 1, Z_FLOOR + 0.01, xc + 3.5, BOARD_Y1 + 0.3, wedge_top + 1, B, "cut")
    box("Press-tab thinning", xc - 4, yb + 8.2, Z_COVER_BACK + TAB_T, xc + 4, yh, Z_FLOOR + 0.1, B, "cut")
    for x0, x1, y0, y1 in ((xc - 5, xc - 4, yb - 1.2, yh), (xc + 4, xc + 5, yb - 1.2, yh), (xc - 5, xc + 5, yb - 1.2, yb - 0.2)):
        box("Press-tab slot", x0, y0, Z_COVER_BACK - 1, x1, y1, Z_FLOOR + 1, B, "cut")
# The bent plug's pocket: from the board's edge to past the plug's end, wide enough
# for the cable to leave it towards the board's USB end, away from the press-tabs.
usb_x = BOARD_X1 - BOARD_USB
box("Plug pocket", usb_x - 9, BOARD_Y1 + 0.3, Z_FLOOR - PLUG_POCKET, usb_x + 18, BOARD_Y1 + 24, Z_FLOOR + 0.01, B, "cut")
# The power switch is only for shipping and storage: a small window for a pen tip.
box("Switch window", BOARD_X1 - BOARD_SWITCH - 6, BOARD_Y1 + 0.4, Z_COVER_BACK - 1,
    BOARD_X1 - BOARD_SWITCH + 6, BOARD_Y1 + 7, Z_FLOOR + 1, B, "cut")

# Battery: low walls on four sides, open at the corners for the leads. Nothing presses on the cell.
wall_top = Z_FLOOR + 6
cx, cy = BATT_X0 + BATT_L / 2, BATT_Y0 + BATT_W / 2
box("Battery wall", BATT_X0 - 2.1, cy - 17, Z_FLOOR, BATT_X0 - 0.5, cy + 17, wall_top, B)
box("Battery wall", BATT_X0 + BATT_L + 0.5, cy - 17, Z_FLOOR, BATT_X0 + BATT_L + 2.1, cy + 17, wall_top, B)
box("Battery wall", cx - 30, BATT_Y0 - 2.1, Z_FLOOR, cx + 30, BATT_Y0 - 0.5, wall_top, B)
box("Battery wall", cx - 30, BATT_Y0 + BATT_W + 0.5, Z_FLOOR, cx + 30, BATT_Y0 + BATT_W + 2.1, wall_top, B)

# USB-C socket in the bottom edge, so the frame charges without leaving the wall.
# The flange sits in a pocket behind a thin wall and two screws from outside
# pull it against that wall. Every cut is open towards the frame, so the cable
# drops in and nothing needs support; the back of the wood closes it over.
top = Z_FRAME_BACK + 1
y_out = -COVER_H / 2
box("USB plug opening", USB_X - 6.5, y_out - 1, USB_Z0 + 0.5, USB_X + 6.5, USB_Y0 + 0.1, top, B, "cut")
box("USB flange pocket", USB_X - USB_FLANGE_W / 2 - 0.25, USB_Y0, USB_Z0 - 0.15,
    USB_X + USB_FLANGE_W / 2 + 0.25, USB_Y0 + USB_FLANGE_T + 0.4, top, B, "cut")
# The body is 1.4 mm deeper than the cavity floor, so its channel runs on into the floor.
box("USB body channel", USB_X - USB_BODY_W / 2 - 0.5, USB_Y0 + USB_FLANGE_T, USB_Z0 - 0.15,
    USB_X + USB_BODY_W / 2 + 0.5, USB_Y0 + USB_LEN + 2, top, B, "cut")
for sx in (1, -1):
    xc, zc = USB_X + sx * USB_HOLES / 2, USB_Z0 + USB_FLANGE_H / 2
    box("USB screw slot", xc - 2.5, y_out - 1, zc - 1.7, xc + 2.5, USB_Y0 + 0.1, zc + 1.7, B, "cut")

# Keyhole for a wall screw, and optional screws into the frame.
cylinder("Keyhole head", 0, 118, Z_COVER_BACK - 1, Z_FLOOR + 1, 9, B, "cut")
box("Keyhole slot", -2.3, 118, Z_COVER_BACK - 1, 2.3, 130, Z_FLOOR + 1, B, "cut")
for sx in (1, -1):
    for sy in (1, -1):
        cylinder("Rim screw hole", sx * 111.5, sy * 100, Z_COVER_BACK - 1, Z_FRAME_BACK + 1, 3.4, B, "cut")
        cylinder("Rim screw counterbore", sx * 111.5, sy * 100, Z_COVER_BACK - 1, Z_COVER_BACK + 3, 6.6, B, "cut")

step("appearance.assign", bodies=[B], color="#3b3f46")
TEST = "--test" in sys.argv
# --test=board: the floor under the driver board (posts, press-tabs, switch window,
# plug pocket); --test=usb: the bottom edge round the USB-C socket.
TEST_PART = next((a.split("=", 1)[1] for a in sys.argv if a.startswith("--test=")), None)
if LATCH_TEST:
    box("Latch test strip", 90, -62, Z_COVER_BACK - 1, COVER_W / 2 + 1, 62, 1, B, "intersect")
    step("file.export_3mf", path="backing-latch-test.3mf", bodies=[B], quality="fine")
elif TEST_PART == "board":
    box("Board test", BOARD_X0 - 6, BOARD_Y0 - 6, Z_COVER_BACK - 1, BOARD_X1 + 16, BOARD_Y1 + 26.5, 1, B, "intersect")
    step("file.export_3mf", path="backing-test-board.3mf", bodies=[B], quality="fine")
elif TEST_PART == "usb":
    box("USB test", USB_X - 20, -COVER_H / 2 - 1, Z_COVER_BACK - 1, USB_X + 20, USB_Y0 + USB_LEN + 6, 1, B, "intersect")
    step("file.export_3mf", path="backing-test-usb.3mf", bodies=[B], quality="fine")
elif TEST:
    # The bottom corner on the driver board's side: the rim, a rim screw hole,
    # the reset press-tab and the switch window.
    box("Test corner", -COVER_W / 2 - 1, -COVER_H / 2 - 1, Z_COVER_BACK - 1, -36, -46, 1, B, "intersect")
    step("file.export_3mf", path="backing-test-corner.3mf", bodies=[B], quality="fine")
else:
    step("solid.split_body", name="Split for the print bed", body=B, plane={"origin": [0, SEAM_Y, 0], "normal": [0, 1, 0]})
    step("body.rename", body=B, name="Backing top")
    step("body.rename", body=B + " (1)", name="Backing bottom")
    step("file.export_3mf", path="backing-top.3mf", bodies=["Backing top"], quality="fine")
    step("file.export_3mf", path="backing-bottom.3mf", bodies=["Backing bottom"], quality="fine")
    step("file.export_step", path="backing.step", bodies=["Backing top", "Backing bottom"])

name = f"backing-test-{TEST_PART}" if TEST_PART else "backing-test" if TEST or LATCH_TEST else "backing"
script = os.path.join(HERE, name + ".script.json")
with open(script, "w") as f:
    json.dump({"commands": steps}, f, indent=1)
sys.exit(subprocess.call(["solidcraft-cli", "run", script, "--script-relative", "--save",
                          os.path.join(HERE, name + ".sc"), "--quiet"]))
