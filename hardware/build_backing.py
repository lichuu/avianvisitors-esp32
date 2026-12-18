#!/usr/bin/env python3
"""Build the printed back cover for the frame with SolidCraft.

  hardware/build_backing.py        # writes backing.sc, backing-*.3mf, backing.step
  hardware/build_backing.py --slider   # the cover with a power switch slider:
                                   # backing-with-slider.sc, backing-*-slider.3mf, backing-slider.*
  hardware/build_backing.py --test=board|switch|usb   # backing-test-*.3mf: the board
                                   # area, its switch end, or the USB corner, for a fit print
                                   # (board and switch: with their words, -labels.3mf)
  hardware/build_backing.py --test # writes backing-test-corner.3mf: one corner, to
                                   # try the fit and a press-tab cheaply

The cover is a lid over the back of an A4 FLYJOE oak frame (the one upstream's
BirdPicBacking fits). The frame's own MDF back is left out: a printed sheet
lies on the glass and ribs on the lid hold the panel stack in. The lid sits on
the wood and carries the driver board, the battery and a USB-C socket. Every dimension is a number in this
file; change one and run it again.

Axes: X across the frame and Y up it, seen from the front; Z = 0 is the ledge
the plexiglass rests on, and the back of the frame is towards -Z. All mm.
"""
from __future__ import annotations

import json
import math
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
# The frame's own MDF back is left out: its clips and hangers are riveted on,
# and the rivets' tabs bear on the back of the display. A printed sheet lies on
# the glass in its place and the cover's ribs hold it there.
SHEET_T = 1.0                        # the sheet; it prints back face down, with its rim on top
SHEET_GAP = 0.3                      # its clearance to the recess wall, each side
RIB_T, RIB_IN = 2.0, 4.0             # the ribs' thickness, and how far inside the glass's edge they run

# --- the panel (Seeed's T133A01 drawing) ---------------------------------------
PANEL_W, PANEL_H, PANEL_T = 208.8, 284.7, 0.85
AA_W, AA_H, AA_TOP = 202.8, 270.4, 3.0   # picture area; 3 mm border at the top and sides
FPC_X, FPC_W, FPC_LEN = 40.24, 134.0, 29.75  # ribbon: start from the left edge, width (approx), length
FPC_TAIL = 30.5                      # the ribbon's connector end
# The glass is centred in the recess by the sheet (a bare panel rattles where
# upstream's Inky has a board the size of the recess): the sheet fills the
# recess and has a rim round its edge, so the glass lies in a shallow pocket.
# That leaves 6.9 mm under it for the ribbon's fold; the firmware moves the
# picture down 25 px so it is centred in the mat's window (collage.h,
# behindA5Mat).
PANEL_UP = 0.0
RIM_T = 0.6                          # the rim's height: less than the glass, so the sheet still presses on the glass
POCKET_GAP = 0.2                     # the pocket's clearance to the glass, each side
SHEET_BAND = 32.0                    # the sheet is a frame this wide; open in the middle, its halves nest on one print bed
BED = 256.0                          # the print bed, square
# The slack round the glass, measured in the frame with the glass pushed into
# one corner. Up and down it is 13.5 mm at one side and 14.25 at the other (the
# recess is not square). Across it is about 3 mm (gauged, not measured), less
# than REBATE_W says.
SLACK_DOWN, SLACK_DOWN_MAX, SLACK_ACROSS = 13.5, 14.25, 3.05

# --- the cover (outline and depths from upstream's BirdPicBacking) ---------------
COVER_W, COVER_H, COVER_D = 231.0, 317.6, 10.0
WALL = 3.0                           # back wall
CORNER_R, CHAMFER = 12.0, 2.0
SEAM_Y = 32.0                        # where the two printed halves meet
# Four countersunk wood screws hold the cover on, two through each printed half,
# in the rim along the top and bottom edges, and each half has one more
# through each side rim. The cover hangs the frame from its
# keyhole, so they carry its weight; snap latches into the recess's groove could
# not (only 1.75 mm of the groove is clear of the MDF, which leaves a barb about
# 0.5 mm of grip, and on the long sides the weight slides them along it). Along
# the top and bottom the wood runs 9.5 mm past the recess, so a screw there
# misses the groove; along the sides it would not. #4 x 3/4" flat-head or
# M3 x 20 countersunk wood screws, into 2 mm pilot holes about 10 mm deep.
SCREW_X, SCREW_Y = 60.0, 153.7       # each screw at (+/-X, +/-Y)
SCREW_D = 2.85                       # the screw's thread (a #4 is 2.84, M3 is 3)
SCREW_HOLE, SCREW_HEAD = 3.4, 6.4    # clearance hole; the countersink at the back face, 90 degrees

# --- the driver board (Seeed's EE02 KiCad file) ----------------------------------
BOARD_L, BOARD_W, BOARD_T = 80.0, 41.23, 1.6
BOARD_HOLES = ((2.47, 2.56), (38.68, 2.56), (2.47, 77.46), (38.68, 77.46))  # (across, along), 2.5 mm
BOARD_SOCKET_AT = 56.76              # ribbon socket centre, along the board from its USB end
BOARD_KEY1, BOARD_RESET, BOARD_SWITCH = 31.59, 59.59, 69.66  # along the board, on its button edge
# The ribbon folds behind the panel with the board's parts facing the panel
# (photo), so its bare back lies on the posts and its parts reach towards the
# frame's MDF back. The buttons push sideways, out of the board's edge. Measured
# on the board (calipers):
PLUNGER_OUT = 1.2                    # how far a plunger tip stands past the board's edge
PLUNGER_UP = 2.2                     # plunger centre off the board's parts side
TAB_T = 1.2                          # thickness of a press-tab's flexing tongue
BOARD_STANDOFF = 2.0                 # clears the solder joints on the board's back
TALLEST_PART = 5.9                   # off the board's parts side
# The XIAO's USB-C port faces the button edge (photo), 14.4 mm from the board's
# USB end, so the bent plug sits just off that edge with its cable leaving past
# the board's end. It is 8 thick and reaches about 6.9 off the parts side (hard
# to measure), further than any part. Its body and strain relief end about
# 22 mm past the port (scaled off a photo).
PLUG_REACH = 6.9
PLUG_PORT_AT, PLUG_BODY = 14.4, 22.0
# The battery socket (J3) is at the board's USB end, opening off that end.
BOARD_BATT_ACROSS = 28.26            # from the button edge
# The board's 2.5 mm holes take the M2 machine screws it comes with; they cut
# their own thread in the posts. 5 mm long or shorter.
BOARD_SCREW_PILOT = 1.7
# The power switch (SW1 in Seeed's board file: an MK-22D18 side-toggle, body 3.2
# tall) has a lever 1.5 mm wide standing 1.78 mm past the button edge, sliding
# along it; ON is towards the board's far end.
SWITCH_LEVER_W, SWITCH_LEVER_OUT = 1.5, 1.78
# The cover comes two ways. Plain: the back is closed over the switch, which
# stays at ON (a board whose lever has broken off, or a frame that needs no
# switch). With --slider: a printed slider in a window works the switch, with ON
# and OFF beside it; that build's files end in -slider.
POWER_SLIDER = "--slider" in sys.argv or "--test=switch" in sys.argv
# The board file does not give the lever's travel. The same switch from another
# maker (MSS22D18) lists 2.0 +/- 0.2 mm.
SWITCH_TRAVEL = 2.0

# --- the battery (7565121 pouch cell) and the USB-C panel socket --------------------
BATT_L, BATT_W, BATT_T = 123.0, 65.0, 7.5
BATT_LEAD = 38.0                     # its lead, plug included: an inch and a half
# A panel-mount extension: a 25 x 8 mm flange with two threaded M3 inserts, the
# socket in its face, and the body and cable going straight back (34.5 mm in
# all). Its other end is a side-bend plug for the board. From the listing's drawing.
USB_FLANGE_W, USB_FLANGE_H = 25.0, 8.0
USB_LEN = 34.5                       # flange face to the end of the strain relief
# Measured on the cable (calipers), except the body's width, scaled off a photo (~12):
USB_FLANGE_T = 6.5                   # flange thickness
USB_BODY_W = 12.5                    # the body behind the flange; 8 tall, flush with the flange
USB_PANEL = 1.6                      # wall left in front of the flange; a pull on the cable meets it
# Along the bottom edge, clear of the panel's ribbon, in the corner by the
# board's switch end: the cable (about 240 mm) runs up past that end, across
# above the press-tabs and back down into the plug, away from the battery.
USB_X = -85.0

# --- derived ---------------------------------------------------------------------
Z_FRAME_BACK = -REBATE_D
Z_COVER_BACK = Z_FRAME_BACK - COVER_D
Z_FLOOR = Z_COVER_BACK + WALL
Z_SHEET_BACK = -(FRONT_T + PANEL_T + SHEET_T)
PANEL_Y0 = -PANEL_H / 2 + PANEL_UP
# The board lies across the frame, ribbon socket edge down, its socket under the ribbon's tail.
TAIL_X = -PANEL_W / 2 + FPC_X + FPC_TAIL / 2
BOARD_X1 = TAIL_X + BOARD_SOCKET_AT          # the USB end, pointing towards +X
BOARD_X0 = BOARD_X1 - BOARD_L
BOARD_Y0 = PANEL_Y0 + 21.4                   # where the folded ribbon reaches, with slack
BOARD_Y1 = BOARD_Y0 + BOARD_W                # the edge with the buttons
# The battery stands upright beside the board's USB end, lead end down, so its
# short lead reaches the board's socket; the lead comes out at the corner
# nearer the board (turn the cell over if it does not). The side rib is its
# far wall.
BATT_X0 = PANEL_W / 2 - RIB_IN - RIB_T - 0.5 - BATT_W
BATT_Y0 = BOARD_Y1 - BOARD_BATT_ACROSS - 4
BATT_X1, BATT_Y1 = BATT_X0 + BATT_W, BATT_Y0 + BATT_L
assert BATT_Y1 + 2.1 <= SEAM_Y - 8, "the battery reaches the seam"
# The lead: from 8 mm along the battery's bottom edge (photo) to the plug's back, 6 mm off the board's end.
assert math.hypot(BATT_X0 + 8 - (BOARD_X1 + 6), 4) + 6 <= BATT_LEAD - 3, "the battery's lead would not reach"
# The plug and the cable's turn (radius 14) need the floor between the board and the battery.
assert BATT_X0 - 2.1 >= BOARD_X1 - PLUG_PORT_AT + PLUG_BODY + 14, "no room for the USB cable to turn"
# The parts and the plug must clear the sheet on the glass.
assert Z_FLOOR + BOARD_STANDOFF + BOARD_T + max(TALLEST_PART, PLUG_REACH) + 0.5 <= Z_SHEET_BACK, "board parts hit the sheet"
# A screw's thread must stay out of the groove and inside the wood's edge.
assert SCREW_Y - SCREW_D / 2 - REBATE_H / 2 >= GROOVE_DEPTH, "rim screws would cut into the groove"
assert COVER_H / 2 - SCREW_Y - SCREW_D / 2 >= 3, "rim screws too near the frame's edge"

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
reference("Driver board", BOARD_X0, BOARD_Y0, Z_FLOOR + BOARD_STANDOFF,
          BOARD_X1, BOARD_Y1, Z_FLOOR + BOARD_STANDOFF + BOARD_T, "#1f5d3a")
reference("Battery", BATT_X0, BATT_Y0, Z_FLOOR, BATT_X1, BATT_Y1, Z_FLOOR + BATT_T, "#b9bcc2")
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

# Ribs stand on the floor and reach into the recess, down to the sheet on the
# glass: screwing the cover to the frame is what holds the plexiglass, mat and
# panel in. They run just inside the glass's edge, down both sides and across
# the top, and across the bottom corner beside the board, with a gap
# where the USB socket drops in; the ribbon folds up through the middle of
# the bottom edge, so that stays clear. Nominally the ribs just touch the sheet.
# A frame whose mat and plexiglass are thinner leaves the stack a little loose:
# a strip of tape along the ribs takes that up.
rib_x = PANEL_W / 2 - RIB_IN
rib_y0, rib_y1 = PANEL_Y0 + 6, PANEL_Y0 + PANEL_H - RIB_IN
for side in (1, -1):
    xs = sorted((side * rib_x, side * (rib_x - RIB_T)))
    box("Side rib", xs[0], rib_y0, Z_FLOOR, xs[1], rib_y1, Z_SHEET_BACK, B)
box("Top rib", -rib_x, rib_y1 - RIB_T, Z_FLOOR, rib_x, rib_y1, Z_SHEET_BACK, B)
# The bottom rib stops each side of the USB socket's channel: the socket drops
# in from above, so nothing may bridge it.
usb_gap = USB_BODY_W / 2 + 2.0                 # the flange's pocket ends short of the rib; only the body passes it
for x0, x1 in ((-rib_x, USB_X - usb_gap), (USB_X + usb_gap, BOARD_X0)):
    box("Bottom rib", x0, rib_y0, Z_FLOOR, x1, rib_y0 + RIB_T, Z_SHEET_BACK, B)
assert -rib_x + 3 <= USB_X - usb_gap and USB_X + usb_gap + 3 <= BOARD_X0, "no room for the bottom rib beside the USB socket"
assert rib_y0 >= USB_Y0 + USB_FLANGE_T + 0.4 + 1, "the bottom rib would cross the flange's pocket"
assert BOARD_Y0 - (rib_y0 + RIB_T) >= 5, "the bottom rib is too near the board"
assert rib_x - RIB_T >= abs(USB_X) + USB_BODY_W / 2 + 0.5 + 1, "a side rib would cut into the USB socket's channel"
assert rib_y0 >= USB_Y0 + USB_FLANGE_T + 0.4 + 1, "a side rib would cut into the USB socket's pocket"

# The sheet: the size of the recess less a little, with a bay in its bottom
# edge where the ribbon folds up. A rim stands on its glass side, all round
# except at the bay, and the glass lies in the pocket inside it: the recess
# places the sheet and the pocket places the glass, so nothing loose has to
# stay put while the cover goes on. The glass stands on the rim's two bottom
# lengths, either side of the ribbon. The pocket's corners are drilled out so
# the glass's corners never bear on plastic. Only its edge does anything, so
# the middle is open: the sheet is a frame, and its two halves are U shapes
# that print together on one bed, one's leg inside the other. Back face down.
SHEET = "Sheet"
sheet_hw = (PANEL_W + SLACK_ACROSS) / 2 - SHEET_GAP
sheet_hh = (PANEL_H + SLACK_DOWN) / 2 - SHEET_GAP
Z_GLASS_BACK = -FRONT_T - PANEL_T
Z_RIM = Z_GLASS_BACK + RIM_T
box("Sheet", -sheet_hw, -sheet_hh, Z_SHEET_BACK, sheet_hw, sheet_hh, Z_RIM, SHEET, "new")
step("solid.chamfer", name="Sheet corners", body=SHEET, distance=1.5, tangent_chain=False,
     edges=[[sx * sheet_hw, sy * sheet_hh, Z_SHEET_BACK + SHEET_T / 2] for sx in (1, -1) for sy in (1, -1)])
pocket_hw = PANEL_W / 2 + POCKET_GAP
pocket_y0, pocket_y1 = PANEL_Y0 - POCKET_GAP, PANEL_Y0 + PANEL_H + POCKET_GAP
box("Glass pocket", -pocket_hw, pocket_y0, Z_GLASS_BACK, pocket_hw, pocket_y1, Z_RIM + 1, SHEET, "cut")
for sx in (1, -1):
    for y in (pocket_y0, pocket_y1):
        cylinder("Glass corner relief", sx * pocket_hw, y, Z_GLASS_BACK, Z_RIM + 1, 1.6, SHEET, "cut")
assert sheet_hw - pocket_hw >= 0.8, "the rim down the sides is too narrow to print"
assert RIM_T <= PANEL_T - 0.15, "the rim would hold the sheet off the glass"
ribbon_left = -PANEL_W / 2 + FPC_X
box("Ribbon bay", ribbon_left - 4, -sheet_hh - 1, Z_SHEET_BACK - 1, ribbon_left + FPC_W + 4, PANEL_Y0 + 12,
    Z_RIM + 1, SHEET, "cut")
assert BOARD_X0 <= ribbon_left - 4, "the bottom rib would press where the sheet has its bay"
assert min(ribbon_left - 4 + sheet_hw, sheet_hw - (ribbon_left + FPC_W + 4)) >= 20, "too little rim under the glass"
box("Sheet window", -sheet_hw + SHEET_BAND, -sheet_hh + SHEET_BAND, Z_SHEET_BACK - 1,
    sheet_hw - SHEET_BAND, sheet_hh - SHEET_BAND, Z_RIM + 1, SHEET, "cut")
assert sheet_hw - SHEET_BAND <= rib_x - RIB_T - 5, "the ribs would miss the sheet's frame"
assert -sheet_hh + SHEET_BAND >= PANEL_Y0 + 12 + 8, "too little of the frame left above the ribbon bay"
step("appearance.assign", bodies=[SHEET], color="#6b7078")

# Driver board: a post under each of its four mounting holes, screwed into. The
# pilot stops 0.5 mm short of the back face, which leaves room for an M2 x 5.
for across, along in BOARD_HOLES:
    x, y = BOARD_X1 - along, BOARD_Y1 - across
    cylinder("Board standoff", x, y, Z_FLOOR, Z_FLOOR + BOARD_STANDOFF, 6, B)
    cylinder("Board screw pilot", x, y, Z_COVER_BACK + 0.5, Z_FLOOR + BOARD_STANDOFF + 1, BOARD_SCREW_PILOT, B, "cut")
assert Z_FLOOR + BOARD_STANDOFF - (Z_COVER_BACK + 0.5) + BOARD_T >= 5 + 1, "an M2 x 5 would bottom in its post"
# Press-tabs: the buttons push sideways, so each gets a tongue cut into the back
# wall with a 45-degree wedge inside. Pressing the tongue into the back drives
# the wedge up past the plunger and pushes it in.
plunger_z = Z_FLOOR + BOARD_STANDOFF + BOARD_T + PLUNGER_UP
for along in (BOARD_KEY1, BOARD_RESET):
    xc = BOARD_X1 - along
    y_tip = BOARD_Y1 + PLUNGER_OUT
    yb = y_tip + 0.3 - (plunger_z - Z_FLOOR)   # the wedge clears the plunger by 0.3 mm at rest
    yh = yb + 26                               # the tongue's hinge
    wedge_top = plunger_z + 1.5                # the slope reaches past the plunger's top
    box("Press-tab wedge", xc - 3, yb, Z_FLOOR, xc + 3, yb + 8, wedge_top, B)
    step("solid.chamfer", name="Press-tab ramp", body=B, distance=wedge_top - Z_FLOOR - 0.1, tangent_chain=False,
         edges=[[xc, yb, wedge_top]])
    # The board and the switch bodies on it come out to its edge: the foot of the
    # ramp is cut back to stay outside it, leaving only the slope that meets the plunger.
    box("Press-tab ramp relief", xc - 3.5, yb - 1, Z_FLOOR + 0.01, xc + 3.5, BOARD_Y1 + 0.3, wedge_top + 1, B, "cut")
    box("Press-tab thinning", xc - 4, yb + 8.2, Z_COVER_BACK + TAB_T, xc + 4, yh, Z_FLOOR + 0.1, B, "cut")
    # The tongue's free end is at the board's edge, so it never rises into the
    # switches' solder joints on the board's back.
    tip = BOARD_Y1 + 0.3
    for x0, x1, y0, y1 in ((xc - 5, xc - 4, tip - 1, yh), (xc + 4, xc + 5, tip - 1, yh), (xc - 5, xc + 5, tip - 1, tip)):
        box("Press-tab slot", x0, y0, Z_COVER_BACK - 1, x1, y1, Z_FLOOR + 1, B, "cut")

# Power switch slider, a separate print. Its knob fills a window in the back
# and stays 0.2 mm inside the back face, because the frame hangs flat on the
# wall. A valley runs across the knob from side to side, open at both sides, so
# a fingertip of any width settles into it and pushes against either slope. Two tabs each side of the knob sit under a 45-degree lip inside
# the window, so pushing the knob cannot lift the slider off the lever. The fork
# on top catches the lever as the board goes on; its lead-in steers the slider
# onto it.
#
# To fit it, lower it into the window's end by the reset tab from inside, where
# notches in the lip let the tabs through, and slide it away from the tab. That
# leaves the window longer than the knob's travel, and a push into the spare
# length must not reach the switch. So the slider has its own stops, just past
# the lever's: towards ON the knob meets the window's end, and towards OFF a
# finger on the slider meets the end of the board. The board is not there when
# the slider goes in, and once it is on, the slider cannot get back to the notches.
#
# It prints standing on the knob's far end, with a 45-degree ramp under the
# fork; the valley's slopes are 35 degrees at their steepest, so they print as they stand.
SLIDER = "Switch slider"
before_slider = len(steps)
lever_x = BOARD_X1 - BOARD_SWITCH                  # the lever, halfway through its travel
board_top = Z_FLOOR + BOARD_STANDOFF + BOARD_T
T2 = SWITCH_TRAVEL / 2
C = 0.2                                       # running clearance
gap_hw = SWITCH_LEVER_W / 2 + C
KNOB_L, KNOB_HW = 16.0, 6.0                   # along the travel; half its width between the tabs
VALLEY, VALLEY_RIM = 2.2, 1.0                 # the valley's depth at its middle; the flat left at each end of the knob
SIDE = 0.3                                    # the knob's clearance to the window each side: it must slide easily
TAB, TAB_L = 0.8, 2.5                         # how far each tab stands out, and its length
LIP = 0.8                                     # the lip's overhang, and its height
INSERT = 3.2                                  # how far past OFF the slider goes in through the notches
CARRIAGE_T = 2.3                              # the slider's plate on the floor
# How far past the lever's own stops the slider's are, once the fork's slack is
# taken up. Towards ON it is the printed window that stops it, and the knob's
# end is the face printed on the bed, so that side gets more.
STOP_ON, STOP_OFF = 0.3, 0.15
on_reach, off_reach = T2 + C + STOP_ON, T2 + C + STOP_OFF  # the slider's travel each way from the middle
way_in = T2 + INSERT                          # from the middle to where the tabs meet the notches
reset_x = BOARD_X1 - BOARD_RESET              # the reset tab's centre line
win_x1 = reset_x - 5 - 2.0                    # 2 mm of wall is left between the window and the tab's slot
k_x1 = win_x1 - C - way_in                    # the knob, mid-travel
k_x0 = k_x1 - KNOB_L
win_x0 = k_x0 - on_reach
# The fork's end towards the reset tab: on its way in it stops short of the tab's wedge.
s_x1 = min(lever_x + gap_hw + 2.0, reset_x - 3 - 0.3 - way_in)
assert s_x1 - (lever_x + gap_hw) >= 1.5, "the fork's wall by the reset tab is too thin"
post_edge = BOARD_Y1 - BOARD_HOLES[0][0] + 3  # the corner post reaches this far past the board's edge
yc = BOARD_Y1 + 2.2 + KNOB_HW + TAB + SIDE    # the window's centre line
lip_z0, lip_z1 = Z_FLOOR - 2 * LIP, Z_FLOOR - LIP

box("Switch slider plate", k_x0, post_edge + 0.4, Z_FLOOR, s_x1, yc + KNOB_HW + SIDE + 2.5,
    Z_FLOOR + CARRIAGE_T, SLIDER, "new")
fork_top = board_top + 3.0
fork_h = fork_top - (Z_FLOOR + CARRIAGE_T)
fork_x0 = lever_x - gap_hw - 2.0
fork_y0, fork_y1 = BOARD_Y1 + 0.3, BOARD_Y1 + SWITCH_LEVER_OUT + 0.5 + 2.0
box("Switch slider fork", fork_x0 - fork_h, fork_y0, Z_FLOOR + CARRIAGE_T, s_x1, fork_y1, fork_top, SLIDER)
step("solid.chamfer", name="Switch slider fork ramp", body=SLIDER, distance=fork_h - 0.01, tangent_chain=False,
     edges=[[fork_x0 - fork_h, (fork_y0 + fork_y1) / 2, fork_top]])
# Open at the top and towards the board, so the lever drops in as the board goes on.
box("Switch slider fork gap", lever_x - gap_hw, BOARD_Y1 - 1, board_top + 0.2,
    lever_x + gap_hw, BOARD_Y1 + SWITCH_LEVER_OUT + 0.5, fork_top + 1, SLIDER, "cut")
step("solid.chamfer", name="Switch slider lead-in", body=SLIDER, distance=0.8, tangent_chain=False,
     edges=[[x, BOARD_Y1 + 1.3, fork_top] for x in (lever_x - gap_hw, lever_x + gap_hw)])
# The OFF stop: it stands past the board's far end, above the corner post, and
# meets the end of the board.
STOP_LAP = 3.0                                # how much of the board's end it faces
stop_x1 = BOARD_X0 - off_reach
box("Switch slider stop", k_x0, BOARD_Y1 - STOP_LAP, Z_FLOOR + CARRIAGE_T, stop_x1, fork_y1, board_top + 1.5, SLIDER)
assert stop_x1 - k_x0 >= 4, "the stop is too short to be stiff"
assert fork_x0 - fork_h >= stop_x1, "the stop runs into the fork's ramp"
box("Switch slider knob", k_x0, yc - KNOB_HW, Z_COVER_BACK + 0.2, k_x1, yc + KNOB_HW, Z_FLOOR + 0.01, SLIDER)
tabs = ((k_x0, k_x0 + TAB_L), (k_x1 - TAB_L, k_x1))
for tx0, tx1 in tabs:
    for side in (-1, 1):
        y_in, y_out = yc + side * (KNOB_HW - 0.01), yc + side * (KNOB_HW + TAB)
        box("Switch slider tab", tx0, min(y_in, y_out), Z_COVER_BACK + 0.2, tx1, max(y_in, y_out), Z_FLOOR - 1.0, SLIDER)
        step("solid.chamfer", name="Switch slider tab bevel", body=SLIDER, distance=0.75, tangent_chain=False,
             edges=[[(tx0 + tx1) / 2, y_out, Z_FLOOR - 1.0]])
# The valley: part of a cylinder lying across the knob.
half = KNOB_L / 2 - VALLEY_RIM
valley_r = (half ** 2 + VALLEY ** 2) / (2 * VALLEY)
step("solid.cylinder", name="Switch slider valley", radius=valley_r, height=2 * (KNOB_HW + TAB) + 2,
     base=[(k_x0 + k_x1) / 2, yc - KNOB_HW - TAB - 1, Z_COVER_BACK + 0.2 + VALLEY - valley_r], axis="Y",
     operation="cut", targets=[SLIDER])
assert half / valley_r <= 0.6, "the valley's slopes are too steep to print standing"
assert Z_COVER_BACK + 0.2 + VALLEY <= Z_FLOOR - 0.5, "the valley cuts through to the plate"
step("appearance.assign", bodies=[SLIDER], color="#3b3f46")

# The window: wide below the lip, narrow through it, with a 45-degree slope
# between (it prints face down, so the slope needs no support).
w_hw, n_hw = KNOB_HW + TAB + SIDE, KNOB_HW + SIDE
box("Switch window", win_x0, yc - w_hw, Z_COVER_BACK - 1, win_x1, yc + w_hw, lip_z1, B, "cut")
box("Switch window neck", win_x0, yc - n_hw, lip_z1 - 0.01, win_x1, yc + n_hw, Z_FLOOR + 1, B, "cut")
for side in (-1, 1):
    y_in, y_out = yc + side * n_hw, yc + side * (w_hw + 1)
    box("Switch lip", win_x0, min(y_in, y_out), lip_z0, win_x1, max(y_in, y_out), lip_z1 + 0.5, "Switch lip", "new")
    step("solid.chamfer", name="Switch lip slope", body="Switch lip", distance=LIP, tangent_chain=False,
         edges=[[(win_x0 + win_x1) / 2, y_in, lip_z0]])
    step("solid.combine", name="Switch lip join", target=B, tools=["Switch lip"], operation="join")
# Notches where the tabs pass the lip, at the slider's way-in position.
for tx0, tx1 in tabs:
    box("Switch window notch", tx0 + way_in - C, yc - w_hw, Z_COVER_BACK - 1,
        tx1 + way_in + C, yc + w_hw, Z_FLOOR + 1, B, "cut")
# Wherever its stops let the slider go, every tab is wholly under the lip.
assert way_in - C - (TAB_L + off_reach) >= 0.1, "at its OFF stop the tabs would reach their notches"
assert (k_x1 - TAB_L) - on_reach >= k_x0 + TAB_L + way_in + C + 0.3, "at its ON stop the near tabs would reach the far notches"
assert yc - w_hw - post_edge >= 1.5, "the window runs into the corner post"
assert CARRIAGE_T - BOARD_STANDOFF >= 0.25, "the fork and the stop would hit the corner post"
assert s_x1 + off_reach <= reset_x - 5 - 1, "in use the slider's plate reaches the reset tab's slot"

if not POWER_SLIDER:
    del steps[before_slider:]                 # the numbers above still place the words below

# Words sunk into the back face: ON and OFF over the switch's window (when it
# has one), and one under the pressing end of each tab. A second body fills the letters, to print
# in another colour; left out, they print as hollows. The sketch looks at the
# back, so its x runs towards -X.
LABELS = "Labels"
LABEL_D = 0.6                                 # three layers deep, so the white hides the black
SWITCH_LABEL_H, TAB_LABEL_H = 4.0, 3.2        # the capitals' heights
tab_label_y = BOARD_Y1 + 0.3 - 1 - 1.5 - TAB_LABEL_H  # 1.5 mm below the slot round a tab's end
WORDS = [("REFRESH", BOARD_X1 - BOARD_KEY1, tab_label_y, TAB_LABEL_H),   # KEY1: a press checks for birds
         ("RESET", reset_x, tab_label_y, TAB_LABEL_H)]
if POWER_SLIDER:
    WORDS += [("ON", win_x0 + 4.2, yc + w_hw + 2.0, SWITCH_LABEL_H),
              ("OFF", win_x1 - 5.2, yc + w_hw + 2.0, SWITCH_LABEL_H)]
# SolidCraft's built-in face is Liberation Sans regular; the bold prints better at
# this size, on a machine that has its file.
try:
    bold = subprocess.run(["fc-list", "Liberation Sans:style=Bold", "file"],
                          capture_output=True, text=True).stdout.split(":")[0].strip()
except OSError:
    bold = ""
face = {"font": bold} if bold else {}
step("sketch.create", name="Labels sketch",
     plane={"origin": [0, 0, Z_COVER_BACK], "x_dir": [-1, 0, 0], "y_dir": [0, 1, 0]})
for word, x, y, height in WORDS:
    step("sketch.text", text=word, at=[-x, y], height=height, align="center", **face)
step("sketch.finish")
step("solid.extrude", name="Labels", sketch="Labels sketch", distance=LABEL_D, direction="negative",
     operation="new", body_name=LABELS)
# The extrude makes a body of each letter; they become one.
letters = sum(len(word) for word, *_ in WORDS)
step("solid.combine", name="Labels as one", target=LABELS, tools=[f"{LABELS} ({n})" for n in range(2, letters + 1)],
     operation="join", touching="one_body")
step("solid.combine", name="Label hollows", target=B, tools=[LABELS], operation="cut", keep_tools=True)
step("appearance.assign", bodies=[LABELS], color="#f2f2f2")

# Battery: low walls on three sides and the side rib on the fourth. The bottom
# wall stops short of the corner the lead leaves by, and the side wall is in
# two lengths, clear of where the USB cable turns. Nothing presses on the cell.
wall_top = Z_FLOOR + 6
box("Battery wall", BATT_X0 + 28, BATT_Y0 - 2.1, Z_FLOOR, BATT_X1 - 3, BATT_Y0 - 0.5, wall_top, B)
box("Battery wall", BATT_X0 + 5, BATT_Y1 + 0.5, Z_FLOOR, BATT_X1 - 3, BATT_Y1 + 2.1, wall_top, B)
box("Battery wall", BATT_X0 - 2.1, BATT_Y0 + 4, Z_FLOOR, BATT_X0 - 0.5, BOARD_Y1 - 2, wall_top, B)
box("Battery wall", BATT_X0 - 2.1, BATT_Y1 - 50, Z_FLOOR, BATT_X0 - 0.5, BATT_Y1 - 8, wall_top, B)

# USB-C socket in the bottom edge, so the frame charges without leaving the wall.
# The flange sits in a pocket behind a thin wall, with a shoulder behind it where
# the pocket narrows to the body's channel, and the back of the wood over it: a
# plug pushed in or pulled out cannot move it, so it needs no screws (they would
# show on the bottom edge). Every cut is open towards the frame, so the cable
# drops in and nothing needs support.
top = Z_FRAME_BACK + 1
y_out = -COVER_H / 2
box("USB plug opening", USB_X - 6.5, y_out - 1, USB_Z0 + 0.5, USB_X + 6.5, USB_Y0 + 0.1, top, B, "cut")
box("USB flange pocket", USB_X - USB_FLANGE_W / 2 - 0.25, USB_Y0, USB_Z0 - 0.15,
    USB_X + USB_FLANGE_W / 2 + 0.25, USB_Y0 + USB_FLANGE_T + 0.4, top, B, "cut")
# The body is 1.4 mm deeper than the cavity floor, so its channel runs on into the floor.
box("USB body channel", USB_X - USB_BODY_W / 2 - 0.5, USB_Y0 + USB_FLANGE_T, USB_Z0 - 0.15,
    USB_X + USB_BODY_W / 2 + 0.5, USB_Y0 + USB_LEN + 2, top, B, "cut")

# A hanger for a wall screw, and the four screws into the frame. The screw heads
# sink flush, so the back still lies flat on the wall; the countersink faces the
# print bed and its 45-degree cone prints without support.
# The battery stands to one side, so the frame does not balance on its centre
# line: by a rough sum of the weights it balances 5 to 8 mm towards the battery.
# The wall screw's head goes in at the round hole and up, then along a rail
# with six notches 4 mm apart; the frame hangs from whichever notch levels it.
HANG_XS = [-4.0 + 4.0 * i for i in range(6)]
hz0, hz1 = Z_COVER_BACK - 1, Z_FLOOR + 1
entry = HANG_XS[2]
cylinder("Keyhole head", entry, 118, hz0, hz1, 9, B, "cut")
box("Keyhole slot", entry - 2.3, 118, hz0, entry + 2.3, 126, hz1, B, "cut")
box("Hanger rail", HANG_XS[0] - 2.3, 125.4, hz0, HANG_XS[-1] + 2.3, 130, hz1, B, "cut")
for x in HANG_XS:
    cylinder("Hanger notch", x, 130, hz0, hz1, 4.6, B, "cut")
assert 130 + 2.3 + 2.5 <= rib_y1 - RIB_T, "a wall screw's head would meet the top rib"
for sx in (1, -1):
    for sy in (1, -1):
        x, y = sx * SCREW_X, sy * SCREW_Y
        cylinder("Rim screw hole", x, y, Z_COVER_BACK - 1, Z_FRAME_BACK + 1, SCREW_HOLE, B, "cut")
        step("solid.chamfer", name="Rim screw countersink", body=B, distance=(SCREW_HEAD - SCREW_HOLE) / 2,
             tangent_chain=False, edges=[[x + SCREW_HOLE / 2, y, Z_COVER_BACK]])

# Each half also gets a screw through each side rim, 32 mm from the seam: the
# ribs press on the display all the way down, and the end screws are far away. The frame's wood is the same width
# all round, so these sit as far in from the edge as the end screws do.
SIDE_SCREW_X, SIDE_SCREW_FROM_SEAM = COVER_W / 2 - 5.5, 32.0
for sx in (1, -1):
    for y in (SEAM_Y - SIDE_SCREW_FROM_SEAM, SEAM_Y + SIDE_SCREW_FROM_SEAM):
        x = sx * SIDE_SCREW_X
        cylinder("Side screw hole", x, y, Z_COVER_BACK - 1, Z_FRAME_BACK + 1, SCREW_HOLE, B, "cut")
        step("solid.chamfer", name="Side screw countersink", body=B, distance=(SCREW_HEAD - SCREW_HOLE) / 2,
             tangent_chain=False, edges=[[x - sx * SCREW_HOLE / 2, y, Z_COVER_BACK]])
assert SIDE_SCREW_X - SCREW_HOLE / 2 - (REBATE_W / 2 - 2) >= 2, "a side screw is too near the inside of the rim"

step("appearance.assign", bodies=[B], color="#3b3f46")

TEST = "--test" in sys.argv
# --test=board: the floor under the driver board (posts and press-tabs);
# --test=switch: the board's switch end (two posts, the reset tab, the switch
# window) and the slider; --test=usb: the bottom edge round the USB-C socket.
TEST_PART = next((a.split("=", 1)[1] for a in sys.argv if a.startswith("--test=")), None)
if TEST_PART == "board":
    for body in (B, LABELS):
        box("Board test", BOARD_X0 - 12, BOARD_Y0 - 6, Z_COVER_BACK - 1, BOARD_X1 + 6, BOARD_Y1 + 26.5, 1, body, "intersect")
    step("file.export_3mf", path="backing-test-board.3mf", bodies=[B], quality="fine")
    step("file.export_3mf", path="backing-test-board-labels.3mf", bodies=[LABELS], quality="fine")
elif TEST_PART == "switch":
    for body in (B, LABELS):
        box("Switch test", BOARD_X0 - 12, BOARD_Y0 - 6, Z_COVER_BACK - 1, BOARD_X1 - BOARD_RESET + 9.5, BOARD_Y1 + 26.5, 1, body, "intersect")
    step("file.export_3mf", path="backing-test-switch.3mf", bodies=[B], quality="fine")
    step("file.export_3mf", path="backing-test-switch-labels.3mf", bodies=[LABELS], quality="fine")
    if POWER_SLIDER:
        step("file.export_3mf", path="backing-slider.3mf", bodies=[SLIDER], quality="fine")
elif TEST_PART == "usb":
    box("USB test", USB_X - 20, -COVER_H / 2 - 1, Z_COVER_BACK - 1, USB_X + 20, USB_Y0 + USB_LEN + 6, 1, B, "intersect")
    step("file.export_3mf", path="backing-test-usb.3mf", bodies=[B], quality="fine")
elif TEST:
    # The bottom corner on the driver board's side: the rim, a rim screw hole
    # and the reset press-tab.
    box("Test corner", -COVER_W / 2 - 1, -COVER_H / 2 - 1, Z_COVER_BACK - 1, -36, -46, 1, B, "intersect")
    step("file.export_3mf", path="backing-test-corner.3mf", bodies=[B], quality="fine")
else:
    step("solid.split_body", name="Split for the print bed", body=B, plane={"origin": [0, SEAM_Y, 0], "normal": [0, 1, 0]})
    step("body.rename", body=B, name="Backing top")
    step("body.rename", body=B + " (1)", name="Backing bottom")
    # Keys lock the halves together at the seam: a round-headed tongue on the
    # bottom half drops into a socket in the top half (that way round, the top
    # half and its piece of the sheet still fit one print bed), one through each side rim
    # and two in the back wall. Each half is screwed to the frame at its far end
    # only, and the ribs are what hold the display in, so without the keys the
    # ends that meet could spring back; the keys line the halves up and the
    # side screws hold the middle down. Press the halves together on a
    # table before the cover goes on.
    rim_x = REBATE_W / 2 - 2 + 4.2            # 1.8 mm of rim left inside the socket, more outside
    KEY_GAP = 0.2
    keys = [(sx * rim_x, 2.2, 4.4, Z_FRAME_BACK) for sx in (1, -1)] + [(sx * 45.0, 4.0, 8.0, Z_FLOOR) for sx in (1, -1)]
    for x, neck, head, z1 in keys:
        y_head = SEAM_Y + head / 2 + 1.5
        for body, gap, op in (("Backing top", KEY_GAP, "cut"), ("Backing bottom", 0.0, "join")):
            za, zb = (Z_COVER_BACK - 1, z1 + 1) if op == "cut" else (Z_COVER_BACK, z1)
            box("Seam key neck", x - neck / 2 - gap, SEAM_Y - 0.5, za, x + neck / 2 + gap, y_head, zb, body, op)
            cylinder("Seam key head", x, y_head, za, zb, head + 2 * gap, body, op)
    step("solid.split_body", name="Split the sheet", body=SHEET, plane={"origin": [0, SEAM_Y, 0], "normal": [0, 1, 0]})
    step("body.rename", body=SHEET, name="Sheet top")
    step("body.rename", body=SHEET + " (1)", name="Sheet bottom")
    if POWER_SLIDER:
        # Only the bottom half and its words differ from the plain cover.
        step("file.export_3mf", path="backing-bottom-slider.3mf", bodies=["Backing bottom"], quality="fine")
        step("file.export_step", path="backing-slider.step", bodies=["Backing top", "Backing bottom"])
        step("file.export_3mf", path="backing-labels-slider.3mf", bodies=[LABELS], quality="fine")
        step("file.export_3mf", path="backing-slider.3mf", bodies=[SLIDER], quality="fine")
    else:
        step("file.export_3mf", path="backing-top.3mf", bodies=["Backing top"], quality="fine")
        step("file.export_3mf", path="backing-bottom.3mf", bodies=["Backing bottom"], quality="fine")
        step("file.export_step", path="backing.step", bodies=["Backing top", "Backing bottom"])
        # Both halves of the sheet as they lie on the bed: the top half moved
        # across by the frame's width and down, so its bar clears the ends of
        # the bottom half's legs and one of its legs lies between them.
        NEST = 2.0
        dx, dy = SHEET_BAND + NEST, SEAM_Y + NEST - (sheet_hh - SHEET_BAND)
        assert 2 * sheet_hw + dx <= BED - 6 and sheet_hh + sheet_hh + dy <= BED - 6, "the sheet's halves do not fit one bed"
        # In the bed's own coordinates (its corner at 0, 0), so a slicer told to
        # keep the layout prints them as they are; kept back from the front
        # edge, where the printer's own corner is out of bounds.
        bx, by = (BED - 2 * sheet_hw - dx) / 2 + sheet_hw, BED - 7 - sheet_hh - dy
        for body, mx, my in (("Sheet bottom", bx, by), ("Sheet top", bx + dx, by + dy)):
            step("solid.move", name=body + " on the bed", bodies=[body], translate=[mx, my, -Z_SHEET_BACK], copy=True,
                 body_name=body + " on the bed")
        step("file.export_3mf", path="backing-sheet.3mf", bodies=["Sheet bottom on the bed", "Sheet top on the bed"], quality="fine")
        step("file.export_3mf", path="backing-labels.3mf", bodies=[LABELS], quality="fine")

name = (f"backing-test-{TEST_PART}" if TEST_PART else "backing-test" if TEST
        else "backing-with-slider" if POWER_SLIDER else "backing")
script = os.path.join(HERE, name + ".script.json")
with open(script, "w") as f:
    json.dump({"commands": steps}, f, indent=1)
sys.exit(subprocess.call(["solidcraft-cli", "run", script, "--script-relative", "--save",
                          os.path.join(HERE, name + ".sc"), "--quiet"]))
