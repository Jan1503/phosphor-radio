"""Phosphor case: 3 mm wood, upright front with the FRS 8 M, above it a sloped panel with VFD and knob.
Run: python phosphor_case.py   -> sheets (SVG) and pictures in this folder.
World: x right, y to the back, z up; x = 0 is the middle, y = 0 the lower front edge."""
import math, os
from lasercase import *

# ---- measures to check before cutting -------------------------------------------------
T = 3.0                   # wood thickness (measure it!)
W, H, D = 164, 163, 107   # outside: width, height, depth at the bottom
TILT = 20                 # the VFD panel leans back, degrees
Z1 = 90                   # height of the upright front, the sloped panel starts there

VFD_PCB = (140, 68)       # Noritake GU128X64-800B
VFD_GLASS = (117, 13)     # measured: width of the glass, its height above the board
VFD_WINDOW = (86, 44.5)   # visible area is 83.05 x 41.45
VFD_S = 39                # middle of the window, from the lower edge of the sloped panel
VFD_PADS = 4              # strips on top of each other; washers make up the rest to the glass height

SPK_Z = 45                # middle of the speaker above the table
SPK_RING = (80, 75)       # spacer: outside, hole
GRILLE = 70               # diameter of the slotted area

KNOB_X, KNOB_D = 69, 7.2  # beside the glass; thread M7
KNOB_PCB = (19, 26, 12)   # KY-040: width, height, depth behind the front (must be less than the glass height)

DAC_PCB, DAC_HOLES = 48, 43   # GEEEDIY PCM5102MK 2.0, hole distance
DAC_SOCKETS = None            # None: one long slot for RCA, jack, RCA. Measured: (x white, x jack, x red), each from
                              # the middle of the board seen from behind, then three round holes are cut
# ---------------------------------------------------------------------------------------

a = math.radians(TILT)
sn, cs = math.sin(a), math.cos(a)
X, Y, Z = (1, 0, 0), (0, 1, 0), (0, 0, 1)
w2 = W / 2 - T                                    # half inner width
top_y = (H - Z1) * math.tan(a)
L = (H - Z1) / cs                                 # height of the sloped panel

# --- body
F = [(10, 22), (40, 52), (70, 82)]                # tabs of floor and top (y)
G = [(38, 48), (58, 68), (78, 88)]
side = (edge((0, 0), (D, 0), [(p, q, -T) for p, q in F]) + [(D, 0)]
        + edge((D, H), (top_y, H), [(D - q, D - p, -T) for p, q in G]) + [(top_y, H), (0, Z1)])
left = Part('side L', side, at=((-W / 2, 0, 0), Y, Z, X), t=T)
right = Part('side R', side, at=((w2, 0, 0), Y, Z, X), t=T)


def deck(name, y0, tabs, z):
    o = [(-w2, y0)] + edge((w2, y0), (w2, D), [(p - y0, q - y0, T) for p, q in tabs]) \
        + edge((w2, D), (-w2, D), []) + edge((-w2, D), (-w2, y0), [(D - q, D - p, T) for p, q in tabs])
    return Part(name, o, at=((0, 0, z), X, Y, Z), t=T)


floor = deck('floor', 0, F, 0)
top = deck('top', top_y + 0.05, G, H - T)

# --- front and VFD panel, glued on the edges of the sides
ax = ((1, 0, 0), (0, sn, cs), (0, -cs, sn))       # x, along the slope, outwards
vh = [rect(-VFD_WINDOW[0] / 2, VFD_S - VFD_WINDOW[1] / 2, VFD_WINDOW[0] / 2, VFD_S + VFD_WINDOW[1] / 2, 2),
      circle(KNOB_X, VFD_S, KNOB_D)]
holes = []
pitch, gap, rib = 7, 4, 5                         # slots like scan lines, a rib in the middle
n = int(GRILLE / 2 // pitch)
for i in range(-n, n + 1):
    y = i * pitch
    h = math.sqrt((GRILLE / 2) ** 2 - (abs(y) + gap / 2) ** 2) if abs(y) + gap / 2 < GRILLE / 2 else 0
    if h > 8:
        holes += [slot(rib / 2, SPK_Z + y - gap / 2, h, SPK_Z + y + gap / 2),
                  slot(-h, SPK_Z + y - gap / 2, -rib / 2, SPK_Z + y + gap / 2)]
fx = (X, Z, (0, -1, 0))
front = Part('front', rect(-W / 2, 0, W / 2, Z1), holes, at=((0, 0, 0),) + fx, t=T)
panel = Part('VFD panel', rect(-W / 2, 0, W / 2, L), vh, at=((0, 0, Z1),) + ax, t=T)


def behind(d, x=0, s=0):
    """Origin of something whose inner face lies d mm behind the sloped panel."""
    return (x, s * sn + d * cs, Z1 + s * cs - d * sn)


o2 = SPK_RING[0] / 2
rings_s = [Part(f'speaker ring {k + 1}', rect(-o2, -o2, o2, o2, 3), [circle(0, 0, SPK_RING[1])],
                at=((0, T * (k + 1), SPK_Z),) + fx, t=T) for k in range(2)]
# VFD supports: left one strip, right a block above and one below the encoder
px0, px1 = VFD_GLASS[0] / 2 + 1.5, w2 - 0.5
py, pk = VFD_PCB[1] / 2, KNOB_PCB[1] / 2 + 1
pads_l, pads_r = [], []
for k in range(VFD_PADS):
    at = (behind(T * (k + 1), 0, VFD_S),) + ax
    pads_l.append(Part(f'VFD L{k + 1}', rect(-px1, -py, -px0, py), at=at, t=T))
    pads_r += [Part(f'R{k + 1}a', rect(px0, pk, px1, py), at=at, t=T), Part(f'R{k + 1}b', rect(px0, -py, px1, -pk), at=at, t=T)]

# --- back: two rings glued in, the wall is screwed onto them
zi0, zi1, web = T, H - T, 12
yb = D - T
frames = [Part(f'back ring {k + 1}', rect(-w2, zi0, w2, zi1), [rect(-w2 + web, zi0 + web, w2 - web, zi1 - web, 3)],
               at=((0, yb - T * k, 0), X, Z, (0, -1, 0)), t=T) for k in range(2)]

# on the back wall: a low shelf for the DAC behind the speaker, an upright bracket for the ESP32 beside it
BX = w2 - web - 3 - T                              # inner face of the brackets, x
SH_Z, ESP_Z = 16, 45                               # underside of the shelf, middle of the ESP32
dac_tabs, esp_tabs = [(-22, -8), (8, 22)], [(22, 28), (62, 68)]
FOOT = 3                                           # spacers under the DAC board
pz = SH_Z + T + FOOT                               # underside of the DAC board
pt = pz + 1.6
# seen from behind the x axis runs to the left
dac_win = [rect(-19, pt - 1, 19, pt + 13, 4)] if DAC_SOCKETS is None else     [circle(-DAC_SOCKETS[0], pt + 7, 10.5), circle(-DAC_SOCKETS[1], pt + 2.8, 7), circle(-DAC_SOCKETS[2], pt + 7, 10.5)]
usb_win = (BX - 11, ESP_Z - 14, BX + 0.5, ESP_Z + 14)         # both USB-C sockets


def bracket(name, x, z0, z1, depth, tabs, h):
    o = [(yb - depth, z0), (yb, z0)] + edge((yb, z0), (yb, z1), [(p - z0, q - z0, T) for p, q in tabs])[1:] + [(yb, z1), (yb - depth, z1)]
    return Part(name, o, h, at=((x, 0, 0), Y, Z, X), t=T)


dy = yb - 0.2 - DAC_PCB / 2                        # middle of the DAC board, y
h2 = DAC_HOLES / 2
sd = 52                                            # depth of the shelf
br_dac = Part('shelf DAC', [(-27, yb - sd), (27, yb - sd), (27, yb)] + edge((27, yb), (-27, yb), [(27 - q, 27 - p, T) for p, q in dac_tabs])[1:] + [(-27, yb)],
              [circle(sx * h2, dy + sy * h2, 3.2) if sy > 0 else slot(sx * h2 - 1.6, dy + sy * h2 - 2.2, sx * h2 + 1.6, dy + sy * h2 + 2.2)
               for sx in (-1, 1) for sy in (-1, 1)], at=((0, 0, SH_Z), X, Y, Z), t=T)
br_esp = bracket('bracket ESP32', BX, 19, 71, 64, esp_tabs,         # slots for cable ties above and below the board
                 [rect(y, z - 1.5, y + 5, z + 1.5) for y in (yb - 54, yb - 20) for z in (ESP_Z - 17, ESP_Z + 17)])
c = 0.3                                            # play of the back wall
bh = dac_win + [rect(*usb_win, 2)]
bh += [rect(p, SH_Z, q, SH_Z + T) for p, q in dac_tabs] + [rect(BX, p, BX + T, q) for p, q in esp_tabs]
bh += [circle(x, z, 3.2) for x in (-w2 + 6, 0, w2 - 6) for z in (zi0 + 6, zi1 - 6)]
bh += [circle(s_ * (w2 - 6), H / 2 + 10, 3.2) for s_ in (-1, 1)]
back = Part('back', rect(-w2 + c, zi0 + c, w2 - c, zi1 - c), bh, at=((0, D, 0), X, Z, (0, -1, 0)), t=T)

wood = [left, right, floor, top, front, panel, *rings_s, *pads_l, *pads_r, *frames, back, br_dac, br_esp]

# --- stand-ins for what goes inside
dk, gn, mt = (45, 45, 50), (30, 110, 60), (190, 190, 195)
d0 = 2 * T
gz = VFD_GLASS[1]
parts = [
    Part('[speaker frame]', rect(-39, -39, 39, 39, 10), at=((0, d0 + 2.5, SPK_Z),) + fx, t=2.5, color=dk, dummy=True),
    Part('[speaker magnet]', circle(0, 0, 74), at=((0, d0 + 44, SPK_Z),) + fx, t=41.4, color=dk, dummy=True),
    Part('[VFD board]', rect(-70, -34, 70, 34), at=(behind(gz + 10, 0, VFD_S),) + ax, t=10, color=gn, dummy=True),
    Part('[VFD glass]', rect(-VFD_GLASS[0] / 2, -32, VFD_GLASS[0] / 2, 32), at=(behind(gz, 0, VFD_S),) + ax, t=gz, color=(20, 60, 60), dummy=True),
    Part('[encoder]', rect(-KNOB_PCB[0] / 2, -KNOB_PCB[1] / 2, KNOB_PCB[0] / 2, KNOB_PCB[1] / 2),
         at=(behind(KNOB_PCB[2], KNOB_X, VFD_S),) + ax, t=KNOB_PCB[2], color=(30, 60, 130), dummy=True),
    Part('[ESP32]', rect(yb - 63, ESP_Z - 14, yb, ESP_Z + 14), at=((BX - 15, 0, 0), Y, Z, X), t=15, color=gn, dummy=True),
    Part('[DAC]', rect(-24, dy - 24, 24, dy + 24), at=((0, 0, pz), X, Y, Z), t=1.6, color=(30, 60, 130), dummy=True),
    Part('[DAC parts]', rect(-18, dy - 23, 18, dy + 24), at=((0, 0, pt), X, Y, Z), t=12, color=dk, dummy=True),
    Part('[RCA jack]', circle(1, pt + 2.8, 6), at=((0, yb + 2.5, 0), X, Z, (0, -1, 0)), t=2.5, color=(220, 110, 140), dummy=True),
] + [Part(f'[RCA {k}]', circle(x, pt + 7, 8.3), at=((0, yb + 8, 0), X, Z, (0, -1, 0)), t=8, color=col, dummy=True)
     for k, x, col in (('L', 12.5, (235, 235, 235)), ('R', -11, (190, 40, 40)))]
knob = Part('[knob]', circle(0, 0, 20), at=((KNOB_X, VFD_S * sn - 5 * cs, Z1 + VFD_S * cs + 5 * sn),) + ax, t=14, color=(60, 60, 64), dummy=True)

if __name__ == '__main__':
    os.chdir(os.path.dirname(os.path.abspath(__file__)))
    everything = wood + parts
    print('collisions:', collisions(everything, tol=0.5) or 'none')
    unit = {back.name, br_dac.name, br_esp.name} | {p.name for p in parts if p.name.startswith(('[ESP', '[DAC', '[RCA'))}
    out = []
    for d in range(2, 80, 6):                      # the back comes out with everything on it
        out += collisions(everything, shift={n_: (0, d, 0) for n_ in unit})
    print('pulling the back out:', out or 'free')

    s1 = Sheet('phosphor-1').add(left, 2, 2).add(right, 113, 2)
    s1.add(panel, 2, 170).add(top, 170, 170)
    s2 = Sheet('phosphor-2').add(frames[0], 2, 2).add(frames[1], 164, 2).add(br_dac, 2, 164).add(br_esp, 62, 164)
    s2.add(rings_s[0], 17, 17).add(rings_s[1], 179, 17)
    for k, p in enumerate(pads_r):
        s2.add(p, 101 + 22 * (k % 2), 17 + 24 * (k // 2))
    s2.add(pads_l[0], 263, 17).add(pads_l[1], 285, 17).add(pads_l[2], 179, 101, turn=True).add(pads_l[3], 179, 123, turn=True)
    s3 = Sheet('phosphor-3').add(back, 2, 2).add(floor, 164, 2, turn=True).add(front, 2, 172)     # same grain as the VFD panel
    sheets = [s1, s2, s3]
    assert sorted(p.name for s in sheets for p, _ in s.items) == sorted(p.name for p in wood)
    for s in sheets:
        s.check(); s.svg(s.name + '.svg'); print(s.name, '%.0f x %.0f' % s.size())
    sheet_overview(sheets, 'phosphor-sheets.png')
    paper([('Front and VFD panel', [(front, 12, 12), (panel, 12, 106), (br_dac, 190, 12), (br_esp, 190, 80)]),
           ('Back wall and side', [(back, 12, 14), (left, 178, 14)])], 'phosphor-paper.pdf')
    up = (0, 0, 1)
    render(everything + [knob], 'phosphor-front.png', (0.45, -1, 0.35), up)
    render(everything + [knob], 'phosphor-back.png', (-0.5, 1, 0.45), up)
    ex = {n_: (0, 95, 0) for n_ in unit}; ex.update({'side R': (70, 0, 0), 'top': (0, 0, 60)})
    render(everything + [knob], 'phosphor-exploded.png', (0.9, 0.75, 0.6), up, explode=ex)
