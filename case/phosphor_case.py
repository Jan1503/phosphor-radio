"""Phosphor case: 3 mm wood, upright front with the FRS 8 M, above it a sloped panel with VFD and knob.
Run: python phosphor_case.py   -> sheets (SVG) and pictures in this folder.
World: x right, y to the back, z up; x = 0 is the middle, y = 0 the lower front edge."""
import math, os
from lasercase import *

# ---- measures to check before cutting -------------------------------------------------
T = 3.0                   # wood thickness (measure it!)
W, H, D = 164, 163, 69    # outside: width, height, depth at the bottom (plus T for the front)
TILT = 20                 # the VFD panel leans back, degrees
Z1 = 90                   # height of the upright front, the sloped panel starts there

VFD_PCB = (140, 68)       # Noritake GU128X64-800B
VFD_GLASS = (117, 60)     # the glass
VFD_DEPTH = (13, 13.5)    # front of the glass above the board: measured, data sheet (15.1 +- 1 with the board)
VFD_REAR = 12             # parts and plugs behind the board, data sheet: at most 12
VFD_OFF = (1.5, 1.8)      # data sheet: the display is this far off the middle of the board, sideways (towards the 26-pin plug) and up or down
VFD_HOLES = (132, 60)     # data sheet: mounting holes, 3.5 mm
VFD_WINDOW = (86, 44.5)   # visible area is 83.05 x 41.45
VFD_S = 39                # middle of the window, from the lower edge of the sloped panel
VFD_PADS = 4              # layers of the blocks; washers make up the rest to the glass height

SPK_Z = 45                # middle of the speaker above the table
SPK_RING = (80, 72, 76)   # spacers: outside, hole in the front one and in the rear one (cut-out 75 in the data sheet)
SPK_SCREWS = 83           # data sheet: its four holes lie on this circle, at 45 degrees
SPK_DEPTH = (2.1, 44.9)   # data sheet FRS 8 M: rim in front of the flange, depth behind its front (47 in all)
SPK_MAGNET = 72.5         # data sheet: diameter
GRILLE = (3, 4.9, 7)      # round holes: diameter, distance, number of rings around the middle one

KNOB_X, KNOB_D = 69, 7.2  # beside the glass; thread M7
KNOB_PCB = (19, 26, 12)   # KY-040: width, height, depth behind the front (must be less than the height of the glass)

DAC_PCB, DAC_HOLES = 48, 42   # GEEEDIY PCM5102MK 2.0, hole distance (measured)
DAC_SOCKETS = (11, 0, -11)    # RCA, jack, RCA from the middle of the board (measured: 13, 24 and 13 mm from its edges)
DAC_RCA, DAC_JACK = (7, 12.5), (2.8, 8)     # middle above the board (confirmed), hole: wide enough for the plug's sleeve

ESP_PCB = (30, 65)            # ESP32 board (measured), upright on a perfboard
PERF, PERF_HOLES = (60, 78), (20 * 2.54, 27 * 2.54)   # the perfboard, cut to size; its four screws sit on holes of its 2.54 grid
MAXA, SHIFT = (19, 19), (16, 26)            # MAX98357A and level shifter, both on the perfboard beside the ESP32 (NOT measured)
PERF_UP = 21                  # height of everything from the bracket: 3 spacer, 1.6 board, 8.5 socket strip, ESP32
ANT = (60, 141, 6.5)          # antenna socket (SMA, thread 6.35 mm) in the back: x, z, hole. On the ESP32's side, as both come out together
CELL = (11, 57, 77)           # room for the cell: thickness, depth, height. 955465 (as in the Regie panel), 955565, 105575
USBC = (20, 14, 15)           # USB-C socket board: width, depth, distance of its two M2.5 holes
USBC_HOLE = 2.9               # its holes: this far behind the front of the socket
HW775 = (25, 16, 19.9)        # charger board; middle of its button from the edge with the solder pads
KEY_HOLE = 4.5                # hole in the back for that button
# ---------------------------------------------------------------------------------------

a = math.radians(TILT)
sn, cs = math.sin(a), math.cos(a)
X, Y, Z = (1, 0, 0), (0, 1, 0), (0, 0, 1)
w2 = W / 2 - T                                    # half inner width
top_y = (H - Z1) * math.tan(a)
L = (H - Z1) / cs                                 # height of the sloped panel

# --- body
F = [(8, 20), (44, 56)]                           # tabs of floor and top (y)
G = [(34, 42), (52, 60)]
FT = [(10, 24), (38, 52), (66, 80)]               # finger joints: front with the sides (z),
PT = [(10, 22), (33, 45), (56, 68)]               # VFD panel with the sides (along the slope),
BT = [(-60, -42), (-9, 9), (42, 60)]              # front with the floor (x)
side = (edge((0, 0), (D, 0), [(p, q, -T) for p, q in F]) + [(D, 0)]
        + edge((D, H), (top_y, H), [(D - q, D - p, -T) for p, q in G]) + edge((top_y, H), (0, Z1), [(L - q, L - p, T) for p, q in PT])
        + edge((0, Z1), (0, 0), [(Z1 - q, Z1 - p, T) for p, q in FT]))
left = Part('side L', side, at=((-W / 2, 0, 0), Y, Z, X), t=T)
right = Part('side R', side, at=((w2, 0, 0), Y, Z, X), t=T)


def deck(name, y0, tabs, z, front=()):
    o = edge((-w2, y0), (w2, y0), [(p + w2, q + w2, T) for p, q in front]) + edge((w2, y0), (w2, D), [(p - y0, q - y0, T) for p, q in tabs]) \
        + edge((w2, D), (-w2, D), []) + edge((-w2, D), (-w2, y0), [(D - q, D - p, T) for p, q in tabs])
    return Part(name, o, at=((0, 0, z), X, Y, Z), t=T)


USB_X, HW_X = -24, -48.5                           # middle of the USB-C socket board and of the HW-775, both on the floor under the DAC
usb_holes = [circle(USB_X + k * USBC[2] / 2, D - T - 0.2 - USBC_HOLE, 2.7) for k in (-1, 1)]
floor = deck('floor', 0, F, 0, BT)
floor.holes = list(floor.holes) + usb_holes
top = deck('top', top_y + 0.05, G, H - T)

# --- front and VFD panel, finger joints with the sides and the floor; between each other and with the top a plain glued edge
def plate(h, tabs, below=()):
    k = W / 2
    return edge((-k, 0), (k, 0), [(p + k, q + k, -T) for p, q in below]) + edge((k, 0), (k, h), [(p, q, -T) for p, q in tabs]) \
        + [(k, h)] + edge((-k, h), (-k, 0), [(h - q, h - p, -T) for p, q in tabs])


ax = ((1, 0, 0), (0, sn, cs), (0, -cs, sn))       # x, along the slope, outwards
vh = [rect(-VFD_WINDOW[0] / 2, VFD_S - VFD_WINDOW[1] / 2, VFD_WINDOW[0] / 2, VFD_S + VFD_WINDOW[1] / 2, 2),
      circle(KNOB_X, VFD_S, KNOB_D)]
gd, gp, gn_ = GRILLE
holes = [circle(0, SPK_Z, gd, 36)] + [circle(gp * k * math.sin(2 * math.pi * i / (6 * k)), SPK_Z + gp * k * math.cos(2 * math.pi * i / (6 * k)), gd, 36)
                                      for k in range(1, gn_ + 1) for i in range(6 * k)]
fx = (X, Z, (0, -1, 0))
front = Part('front', plate(Z1, FT, BT), holes, at=((0, 0, 0),) + fx, t=T)
panel = Part('VFD panel', plate(L, PT), vh, at=((0, 0, Z1),) + ax, t=T)


def behind(d, x=0, s=0):
    """Origin of something whose inner face lies d mm behind the sloped panel."""
    return (x, s * sn + d * cs, Z1 + s * cs - d * sn)


o2 = SPK_RING[0] / 2
SPK_AT = [(45 + 90 * i, SPK_SCREWS / 2 * math.cos(math.radians(45 + 90 * i)), SPK_SCREWS / 2 * math.sin(math.radians(45 + 90 * i))) for i in range(4)]


def hexagon(x, y, turn=0):
    """Pocket for an M3 nut, a corner at the angle "turn"."""
    return [(x + 5.5 / math.sqrt(3) * math.cos(math.radians(turn + 60 * i)), y + 5.5 / math.sqrt(3) * math.sin(math.radians(turn + 60 * i))) for i in range(6)]


# M3 nuts sit in the front ring, between the front and the rear ring; flat side towards the speaker's opening
rings_s = [Part(f'speaker ring {k + 1}', rect(-o2, -o2, o2, o2, 3),
                [circle(0, 0, SPK_RING[1 + k])] + [circle(x, y, 3.4) if k else hexagon(x, y, w + 30) for w, x, y in SPK_AT],
                at=((0, T * (k + 1), SPK_Z),) + fx, t=T) for k in range(2)]
# VFD supports: a block at each of its four holes, with an M3 nut in the second layer from the front. They are screwed to
# the VFD first and glued on with it, so they follow the board whichever way round it is off the middle (VFD_OFF)


def vfd_block(sx, sy, off, n):
    hx, hy = sx * VFD_HOLES[0] / 2 + off[0], sy * VFD_HOLES[1] / 2 + off[1]
    xs, ys = sorted((hx - sx * 5, hx + sx * 9)), sorted((hy - sy * 14, hy + sy * (4.5 if n else 3.5)))     # the front layer is shorter: room for the top
    hole = hexagon(hx, hy) if n == 1 else circle(hx, hy, 3.4)               # flat side of the nut towards the near edge
    return Part(f"VFD {'ab'[sy < 0]}{'LR'[sx > 0]}{n + 1}", rect(xs[0], ys[0], xs[1], ys[1]), [hole], at=(behind(T * (n + 1), 0, VFD_S),) + ax, t=T)


vfd_off = (-VFD_OFF[0], -VFD_OFF[1])                # middle of the board, seen from the display, as in the data sheet
pads = [vfd_block(sx, sy, vfd_off, n) for sx in (-1, 1) for sy in (-1, 1) for n in range(VFD_PADS)]

# --- back: two rings glued in, the wall is screwed onto them with M3
zi0, zi1, web = T, H - T, 12
ws = 7                                             # narrow at the sides, so the VFD board (140) passes
yb = D - T
# lower below the cell (right, x > 34): that is how one up to 77 mm high gets in and out past the VFD
# open at the bottom where the charger stands on the floor (x -62.5 to -12)
ring = [(-12, zi0), (w2, zi0), (w2, zi1), (-w2, zi1), (-w2, zi0), (-62.5, zi0), (-62.5, zi0 + web), (-w2 + ws, zi0 + web), (-w2 + ws, zi1 - web),
        (w2 - ws, zi1 - web), (w2 - ws, zi0 + 5), (34, zi0 + 5), (34, zi0 + web), (-12, zi0 + web)]
frames = [Part(f'back ring {k + 1}', ring, at=((0, yb - T * k, 0), X, Z, (0, -1, 0)), t=T) for k in range(2)]

# on the back wall: an upright bracket on each side of the speaker.
# Seen from behind the x axis runs to the left: the DAC bracket (x < 0) is on the right there, ESP32 and cell on the left.
BX = w2 - web - 3 - T                              # inner face of the brackets, x
DAC_Z, ESP_Z = 46, 48                            # middle of the DAC board and of the ESP32, which stands upright
br_tabs = [(26, 36), (56, 66)]
FOOT = 3                                           # spacers under the DAC board
dx0 = -BX + FOOT                                   # the side of the DAC board that faces the bracket
dx1 = dx0 + 1.6                                    # its side with the parts, they point to the middle
dy = yb - 0.2 - DAC_PCB / 2                        # middle of the DAC board, y
h2 = DAC_HOLES / 2
dac_win = [circle(dx1 + x, DAC_Z + z, d) for z, (x, d) in zip(DAC_SOCKETS, (DAC_RCA, DAC_JACK, DAC_RCA))]


def bracket(name, x, z0, z1, depth, tabs, h):
    o = [(yb - depth, z0), (yb, z0)] + edge((yb, z0), (yb, z1), [(p - z0, q - z0, T) for p, q in tabs])[1:] + [(yb, z1), (yb - depth, z1)]
    return Part(name, o, h, at=((x, 0, 0), Y, Z, X), t=T)


br_dac = bracket('bracket DAC', -BX - T, 20, 72, 52, br_tabs,
                 [circle(dy + sy * h2, DAC_Z + sz * h2, 3.2) if sy > 0 else
                  slot(dy + sy * h2 - 2.2, DAC_Z + sz * h2 - 1.6, dy + sy * h2 + 2.2, DAC_Z + sz * h2 + 1.6) for sy in (-1, 1) for sz in (-1, 1)])
ey = yb - 1 - PERF[0] / 2                          # middle of the perfboard, y
ey0, ey1 = ey - PERF[0] / 2 + 0.5, ey + PERF[0] / 2     # amp and level shifter in front, the ESP32 at the back
br_esp = bracket('bracket ESP32', BX, ESP_Z - 39, ESP_Z + 39, yb - 4, br_tabs,
                 [circle(ey + sy * PERF_HOLES[0] / 2, ESP_Z + sz * PERF_HOLES[1] / 2, 2.6) for sy in (-1, 1) for sz in (-1, 1)])
# on the floor: a base for both boards, a second layer under the USB-C socket board (its window must not cut the back's edge).
# The socket ends at the inside of the back wall, the plug goes through it; two M2.5 from below through floor and wood.
hw_y = yb - 1 - HW775[1]                           # front edge of the HW-775
st = 2 * T                                         # top of the base
base = Part('charger base', rect(-61.8, hw_y - 5, -13.2, yb - 0.5), usb_holes, at=((0, 0, T), X, Y, Z), t=T)
riser = Part('USB riser', rect(USB_X - 10, yb - 14.7, USB_X + 10, yb - 0.5), usb_holes, at=((0, 0, st), X, Y, Z), t=T)
# keeps the HW-775 from sliding forward when its button is pressed from behind
stop = Part('stop HW-775', rect(HW_X - 10, hw_y - 5, HW_X + 10, hw_y - 0.1), at=((0, 0, st), X, Y, Z), t=T)
usb_z = st + T + 1.6 + 1.6                         # middle of the socket
key = (HW_X - HW775[0] / 2 + HW775[2], st + 1 + 1.6 + 1.5)          # button: pads on the left seen from the front, 1 mm of tape under the board
c = 0.3                                            # play of the back wall
bh = dac_win + [rect(USB_X - 7, usb_z - 4.5, USB_X + 7, usb_z + 4.5, 2.5), circle(*key, KEY_HOLE), circle(*ANT)]
bh += [rect(x, p, x + T, q) for p, q in br_tabs for x in (BX, -BX - T)]
# screws: none where a tip could reach the cell (x > 60, z < 90)
SCREWS = [(x, zi0 + 6) for x in (-70, -4, 27)] + [(x, zi1 - 6) for x in (-w2 + 6, 0, w2 - 6)]
assert not any(x > w2 - CELL[0] - 4 and z < T + CELL[2] + 6 for x, z in SCREWS)
bh += [circle(x, z, 3.4) for x, z in SCREWS]
# the rings take them: round holes in the rear one, pockets for M3 nuts in the one in front of it
frames[0].holes += [circle(x, z, 3.4) for x, z in SCREWS]
frames[1].holes += [hexagon(x, z) for x, z in SCREWS]
back = Part('back', rect(-w2 + c, zi0 + c, w2 - c, zi1 - c), bh, at=((0, D, 0), X, Z, (0, -1, 0)), t=T)

wood = [left, right, floor, top, front, panel, *rings_s, *pads, *frames, back, br_dac, br_esp, base, riser, stop]

# --- stand-ins for what goes inside
dk, gn, mt = (45, 45, 50), (30, 110, 60), (190, 190, 195)
d0 = 2 * T
gz, vx = VFD_DEPTH[1], VFD_GLASS[0] / 2
parts = [
    Part('[speaker rim]', circle(0, 0, 75), [circle(0, 0, 70)], at=((0, d0, SPK_Z),) + fx, t=SPK_DEPTH[0], color=dk, dummy=True),
    Part('[speaker frame]', rect(-39, -39, 39, 39, 10), at=((0, d0 + 2.5, SPK_Z),) + fx, t=2.5, color=dk, dummy=True),
    Part('[speaker magnet]', circle(0, 0, SPK_MAGNET), at=((0, d0 + SPK_DEPTH[1], SPK_Z),) + fx, t=SPK_DEPTH[1] - 2.6, color=dk, dummy=True),
    # its terminals point to the DAC's side: below is the floor, above the VFD (read off the drawing: 42 mm from the middle)
    Part('[speaker terminals]', rect(-43, SPK_Z - 13, -38, SPK_Z + 13), at=((0, d0 + 21, 0),) + fx, t=15, color=mt, dummy=True),
    Part('[speaker screws]', circle(SPK_AT[0][1], SPK_AT[0][2], 6), at=((0, d0 + 5, SPK_Z),) + fx, t=2.5, color=mt, dummy=True),
    *[Part(f'[back screw {i}]', circle(x, z, 3), at=((0, D, 0), X, Z, (0, -1, 0)), t=10, color=mt, dummy=True) for i, (x, z) in enumerate(SCREWS)],
    Part('[capacitor]', rect(20, 30, 42, 40, 4), at=((-w2 + 0.5, 0, 0), Y, Z, X), t=10, color=(40, 60, 120), dummy=True),
    Part('[VFD board]', rect(-70 - VFD_OFF[0], -34 - VFD_OFF[1], 70 + VFD_OFF[0], 34 + VFD_OFF[1]), [circle(sx * VFD_HOLES[0] / 2 + vfd_off[0], sy * VFD_HOLES[1] / 2 + vfd_off[1], 3.5) for sx in (-1, 1) for sy in (-1, 1)], at=(behind(gz + 1.6, 0, VFD_S),) + ax, t=1.6, color=gn, dummy=True),
    Part('[VFD parts]', rect(-70, -32, 70, 32), at=(behind(gz + 1.6 + VFD_REAR, 0, VFD_S),) + ax, t=VFD_REAR, color=gn, dummy=True),
    Part('[VFD glass]', rect(-vx, -VFD_GLASS[1] / 2, vx, VFD_GLASS[1] / 2), at=(behind(gz, 0, VFD_S),) + ax, t=gz, color=(20, 60, 60), dummy=True),
    Part('[encoder]', rect(-KNOB_PCB[0] / 2, -KNOB_PCB[1] / 2, KNOB_PCB[0] / 2, KNOB_PCB[1] / 2),
         at=(behind(KNOB_PCB[2], KNOB_X, VFD_S),) + ax, t=KNOB_PCB[2], color=(30, 60, 130), dummy=True),
    Part('[cell]', rect(1.5, T + 1, 1.5 + CELL[1], T + 1 + CELL[2], 2), at=((w2 - 0.5 - CELL[0], 0, 0), Y, Z, X), t=CELL[0], color=(205, 170, 70), dummy=True),
    Part('[ESP32 perfboard]', rect(ey - PERF[0] / 2, ESP_Z - PERF[1] / 2, ey + PERF[0] / 2, ESP_Z + PERF[1] / 2), at=((BX - 4.6, 0, 0), Y, Z, X), t=1.6, color=(190, 150, 70), dummy=True),
    Part('[ESP32]', rect(ey1 - ESP_PCB[0], ESP_Z - ESP_PCB[1] / 2, ey1, ESP_Z + ESP_PCB[1] / 2), at=((BX - PERF_UP, 0, 0), Y, Z, X), t=PERF_UP - 4.7, color=gn, dummy=True),
    Part('[MAX98357A]', rect(ey0, ESP_Z - 36, ey0 + MAXA[0], ESP_Z - 36 + MAXA[1]), at=((BX - 19, 0, 0), Y, Z, X), t=14.3, color=(90, 40, 120), dummy=True),
    Part('[level shifter]', rect(ey0 + 1, ESP_Z + 2, ey0 + 1 + SHIFT[0], ESP_Z + 2 + SHIFT[1]), at=((BX - 12, 0, 0), Y, Z, X), t=7.3, color=(150, 30, 30), dummy=True),
    Part('[ANT inside]', circle(ANT[0], ANT[1], 11), at=((0, yb - 0.1, 0), X, Z, (0, -1, 0)), t=12, color=(200, 170, 80), dummy=True),
    Part('[ANT thread]', circle(ANT[0], ANT[1], 6), at=((0, yb + 9, 0), X, Z, (0, -1, 0)), t=9, color=(200, 170, 80), dummy=True),
    Part('[DAC]', rect(dy - 24, DAC_Z - 24, dy + 24, DAC_Z + 24), at=((dx0, 0, 0), Y, Z, X), t=1.6, color=(30, 60, 130), dummy=True),
    Part('[DAC parts]', rect(dy - 23, DAC_Z - 18, dy + 24, DAC_Z + 18), at=((dx1, 0, 0), Y, Z, X), t=12, color=dk, dummy=True),
    Part('[USB-C board]', rect(USB_X - 10, yb - 14.7, USB_X + 10, yb - 0.7, 1), at=((0, 0, st + T), X, Y, Z), t=1.6, color=(30, 90, 140), dummy=True),
    Part('[USB-C socket]', rect(USB_X - 4.5, yb - 7.5, USB_X + 4.5, yb - 0.2), at=((0, 0, st + T + 1.6), X, Y, Z), t=3.3, color=mt, dummy=True),
    Part('[USB-C plug]', rect(USB_X - 6.2, usb_z - 3.5, USB_X + 6.2, usb_z + 3.5, 2.5), at=((0, yb + 22, 0), X, Z, (0, -1, 0)), t=21.9, color=dk, dummy=True),
    Part('[HW-775]', rect(HW_X - HW775[0] / 2, yb - 1 - HW775[1], HW_X + HW775[0] / 2, yb - 1), at=((0, 0, st + 1), X, Y, Z), t=5, color=(25, 25, 30), dummy=True),
    Part('[HW-775 button]', circle(*key, 2.5), at=((0, yb + 1, 0), X, Z, (0, -1, 0)), t=2, color=(240, 240, 240), dummy=True),
    Part('[RCA jack]', circle(dx1 + DAC_JACK[0], DAC_Z + DAC_SOCKETS[1], 6), at=((0, yb + 2.5, 0), X, Z, (0, -1, 0)), t=2.5, color=(220, 110, 140), dummy=True),
] + [Part(f'[RCA {k}]', circle(dx1 + DAC_RCA[0], DAC_Z + x, 8.3), at=((0, yb + 8, 0), X, Z, (0, -1, 0)), t=8, color=col, dummy=True)
     for k, x, col in (('L', DAC_SOCKETS[0], (235, 235, 235)), ('R', DAC_SOCKETS[2], (190, 40, 40)))]
knob = Part('[knob]', circle(0, 0, 20), at=((KNOB_X, VFD_S * sn - 5 * cs, Z1 + VFD_S * cs + 5 * sn),) + ax, t=14, color=(60, 60, 64), dummy=True)

def check_holes(sheet, gap=1.0):
    """Openings of a part must keep some wood between each other and to its edge."""
    for part, C in sheet.items:
        E = [np.array([(x1 + (x2 - x1) * t, y1 + (y2 - y1) * t) for (x1, y1), (x2, y2) in zip(c, c[1:] + c[:1])
                       for t in np.linspace(0, 1, 2 + int(math.dist((x1, y1), (x2, y2)) / 0.5))]) for c in C]
        box = [(e.min(0) - gap, e.max(0) + gap) for e in E]
        for i in range(len(E)):
            for j in range(i):
                if (box[i][0] < box[j][1]).all() and (box[j][0] < box[i][1]).all():
                    m = np.sqrt(((E[i][:, None] - E[j][None]) ** 2).sum(2)).min()
                    assert m > gap, f'{part.name}: only {m:.2f} mm of wood at {E[i].mean(0).round()}'


if __name__ == '__main__':
    os.chdir(os.path.dirname(os.path.abspath(__file__)))
    everything = wood + parts
    print('collisions:', collisions(everything, tol=0.5) or 'none')
    unit = {back.name, br_dac.name, br_esp.name} | {p.name for p in parts if p.name.startswith(('[ESP', '[DAC', '[RCA', '[back', '[ANT', '[MAX', '[level'))}
    out = []
    for d in range(2, 80, 6):                      # the back comes out with everything on it
        out += collisions(everything, shift={n_: (0, d, 0) for n_ in unit})
    for sx, sy in ((1, 1), (1, -1), (-1, 1)):      # the board turned or mirrored: the blocks must still fit
        blocks = [vfd_block(a_, b_, (sx * VFD_OFF[0], sy * VFD_OFF[1]), n) for a_ in (-1, 1) for b_ in (-1, 1) for n in range(VFD_PADS)]
        out += collisions(blocks + [left, right, top, front, panel, *rings_s] + [p for p in parts if p.name in ('[encoder]', '[VFD glass]', '[cell]')], tol=0.5)
    print('pulling the back out, VFD the other way round:', out or 'free')

    s1 = Sheet('phosphor-1').add(frames[0], 2, 2).add(frames[1], 164, 2).add(front, 2, 163).add(panel, 170, 163)     # same grain
    s1.add(rings_s[0], 17, 17).add(rings_s[1], 173.5, 17).add(base, 179, 100).add(riser, 231, 100).add(stop, 92, 101)
    for k, p in enumerate(pads):
        s1.add(p, *((100 + 17 * (k % 3), 17 + 20.5 * (k // 3)) if k < 12 else (17 + 17 * (k - 12), 101)))
    s2 = Sheet('phosphor-2').add(left, 2, 2).add(right, 76, 2).add(back, 150, 2).add(top, 309.5, 2, turn=True)
    s2.add(floor, 2, 168).add(br_esp, 168, 168, turn=True).add(br_dac, 248, 168)
    sheets = [s1, s2]
    assert sorted(p.name for s in sheets for p, _ in s.items) == sorted(p.name for p in wood)
    for s in sheets:
        s.check(); check_holes(s); s.svg(s.name + '.svg'); print(s.name, '%.0f x %.0f' % s.size())
    sheet_overview(sheets, 'phosphor-sheets.png')
    paper([('Front and VFD panel', [(front, 12, 12), (panel, 12, 106), (br_dac, 190, 10), (br_esp, 190, 66), (base, 190, 148)]),
           ('Back wall and side', [(back, 12, 20), (left, 178, 20)]),
           ('Speaker rings and one VFD block', [(rings_s[0], 12, 20), (rings_s[1], 100, 20), (pads[1], 190, 20)])], 'phosphor-paper.pdf')
    up = (0, 0, 1)
    render(everything + [knob], 'phosphor-front.png', (0.45, -1, 0.35), up)
    render(everything + [knob], 'phosphor-back.png', (-0.5, 1, 0.45), up)
    ex = {n_: (0, 95, 0) for n_ in unit}; ex.update({'[USB-C plug]': (0, 40, 0), 'side R': (70, 0, 0), 'top': (0, 0, 60)})
    render(everything + [knob], 'phosphor-exploded.png', (0.9, 0.75, 0.6), up, explode=ex)
    inw = lambda d: (0, d * cs, -d * sn)            # the VFD with its blocks, pulled off the panel
    vfd = {p.name: inw(30 + 12 * int(p.name[-1])) for p in pads}
    vfd.update({'[VFD glass]': inw(95), '[VFD board]': inw(95)})
    render([panel] + pads + [p for p in parts if p.name in ('[VFD glass]', '[VFD board]', '[encoder]')], 'phosphor-vfd.png', (0.9, 0.75, 0.75), up, explode=vfd)
    spk = {p.name: (0, 45 + 30 * (p.name == '[speaker magnet]'), 0) for p in parts if p.name.startswith('[speaker')}
    render([front] + rings_s + [p for p in parts if p.name.startswith('[speaker')], 'phosphor-speaker.png', (-0.7, 1, 0.5), up,
           explode={**spk, rings_s[0].name: (0, 12, 0), rings_s[1].name: (0, 24, 0)})
    render([p for p in everything if p.name in unit], 'phosphor-boards.png', (-0.75, -1, 0.5), up)     # the back wall from the inside
    render([floor, left, *frames, base, riser, stop] + [p for p in parts if p.name.startswith(('[speaker', '[USB', '[HW', '[cap'))], 'phosphor-charger.png', (0.35, 1, 0.55), up)
