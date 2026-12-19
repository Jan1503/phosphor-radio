# Phosphor case (3 mm wood)

<p align="center">
<img src="photos/front.jpg" width="440" alt="The finished case from the front"> <img src="photos/back.jpg" width="357" alt="The finished case from the back">
</p>

Outside 164 × 163 mm, 72 mm deep at the bottom and about 45 mm at the top. The lower front with the speaker is
upright; the VFD panel above it leans back 20°. A 5000 mAh cell stands beside the speaker, an HW-775 charges it over
USB-C. Two sheets of wood. Parts overview: `phosphor-sheets.png`, assembly: `phosphor-exploded.png`.
All dimensions are at the top of `phosphor_case.py`; after a change run `python phosphor_case.py` (takes a few minutes).

| | |
|:-:|:-:|
| ![VFD from behind](photos/vfd.jpg) | ![Boards on the back panel](photos/boards.jpg) |
| The VFD on its four blocks | Back panel laid down: perfboard with the ESP32 on the left, DAC on the right |
| ![Inside](photos/inside.jpg) | ![Playing](photos/playing.jpg) |
| Inside: speaker, perfboard, cell and charger | Done |
| ![Radio](photos/radio.jpg) | ![On the sideboard](photos/room.jpg) |
| Playing a station | On the sideboard |

## What holds what
| Part | Fastened with |
|---|---|
| Speaker | 4 × M3×8 from behind into nuts inside the wooden rings (`phosphor-speaker.png`) |
| VFD | 4 × M3×12 into nuts inside the wooden blocks, blocks glued to the panel (`phosphor-vfd.png`) |
| Encoder | its own nut on the outside of the panel |
| ESP32, MAX98357A, level shifter | on one perfboard, that on the ESP32 bracket with 4 screws and 3 mm spacers (`phosphor-boards.png`) |
| DAC | on the DAC bracket, 4 screws and 3 mm spacers |
| USB-C socket board | on the floor on two layers of wood, 2 × M2.5 right through (`phosphor-charger.png`) |
| HW-775 | on the same wooden base with 1 mm foam tape, in front of it a glued wooden stop against the push on its button |
| Capacitor for the VFD | hot glue on the side wall behind the DAC bracket (on the right seen from behind) |
| Cell | stands on the floor, one strip of soft double-sided foam tape to the side wall, foam around it |
| Antenna | its own nut on the outside of the back |
| Brackets | tabs glued into the back |
| Front, VFD panel | finger joints with the sides, the front also with the floor, glued |
| Back | 6 × M3×10 from outside into nuts inside the back rings |

## Measure before cutting
| What | assumed | variable |
|---|---|---|
| DAC: sockets, holes | RCA 13 mm from each edge, jack 24 mm, holes 42 × 42 mm (measured; the front two are slots) | `DAC_SOCKETS`, `DAC_HOLES` |
| DAC: height of the socket centers above the board | RCA 7 mm, jack 2.8 mm (confirmed) | `DAC_RCA`, `DAC_JACK` |
| Antenna | standard SMA socket, 6.35 mm, hole 6.5 mm; its thread must be long enough for 3 mm of wood and the nut | `ANT` |
| ESP32 board | 30 × 65 mm (measured) | `ESP_PCB` |
| Perfboard for the ESP32 | 60 × 78 mm, cut from a larger 2.54 mm perfboard; screws on its grid, 20 × 27 steps apart (50.8 × 68.58 mm); at most 21 mm high from the bracket, spacers included | `PERF`, `PERF_HOLES`, `PERF_UP` |
| MAX98357A, level shifter | at most 19 × 19 and 16 × 26 mm (**not measured**), the MAX at most 14 mm high above the perfboard, screw terminal included | `MAXA`, `SHIFT` |
| Encoder | 19 × 26 mm (KY-040), 12 mm behind the front (must stay below 13), M7 (checked) | `KNOB_PCB`, `KNOB_D` |
| Cell with its protection circuit | at most 11 × 57 × 77 mm (955465, 955565) | `CELL` |
| USB-C socket board, HW-775 | the same as in the Regie panel: 20 × 14 mm, holes 15 mm apart; 25 × 16 mm, button 19.9 mm from the pads' edge (from a photo) | `USBC`, `HW775` |
| Wood thickness | 3.0 mm (measured) | `T` |
| Speaker FRS 8 M | data sheet: 78 mm frame, magnet 72.5 mm, 44.9 mm behind the flange, four holes on an 83 mm circle | `SPK_...` |
| VFD | data sheet: board 140 × 68 mm, holes 132 × 60 mm, 12 mm behind it at most | `VFD_...` |

The display does not sit in the middle of the VFD's board: by the data sheet it is off by 1.5 mm sideways and 1.8 mm up
or down. The window is for the display in the middle; the blocks follow the board. So line the VFD up by
its lit picture, not by the edges of the board. The 12 mm are without a plug on the 26-pin connector: the plug and its
cable have about 20 mm before they reach the back ring.

Then print `phosphor-paper.pdf` at 100 % ("Actual size") on A4, measure the 100 mm line and lay the VFD, encoder,
speaker and boards on it. The third page has the speaker rings: the holes must match the ones of the speaker.

## LightBurn
Import the SVG and turn on "Cut inner shapes first" (other parts lie inside the rings).
The dimensions are nominal: set the cut width as "Kerf Offset". Cut `fit-test.svg` first and change the kerf offset
until parts A and B fit tightly together without a hammer. The grille has 169 holes of 3 mm with 1.9 mm of wood between
them: try a corner of it on scrap too.

## Assembly
1. Glue bottom, top and sides. Glue the two back rings onto each other first, with screws through the holes so that they
   line up: ring 1 (round holes) to the back, ring 2 (hexagonal pockets) to the inside. Press an M3 nut into each pocket
   from the inside and fix its edge with a drop of superglue, none in the thread. Then glue the rings into the case, the
   low part of the opening on the cell's side (on the left seen from behind), the rear face 3 mm below the edges (use the
   back panel as a gauge, but do not glue it).
2. Fasten the speaker (`phosphor-speaker.png`). It is heavy (0.5 kg), so it gets machine screws and nuts, no wood screws.
   - Lay an M3 nut into each of the four hexagonal holes of speaker ring 1 and glue ring 2 (the larger opening, round holes) on
     top. Put screws through while the glue dries. No glue on the nuts.
   - Glue ring 1 with its nuts onto the lower front from the inside, round the grille, the middle of the rings 45 mm above the lower edge.
     If you like, put thin black speaker cloth between them: it hides the cone.
   - Solder two wires of about 20 cm to the terminals (wide = +, narrow = −). Plugs on the terminals would take too much room.
   - Screw the speaker on from behind: M3 × 8 and washers of 1 mm in all (its holes are 4.5 × 5.5 mm). The screw must not press
     on the front: if it stops before the speaker is tight, add a washer. Tighten crosswise and gently.
   - **The terminals point to the DAC's side** (right, seen from behind). Below they would hit the floor, above the VFD,
     on the other side the perfboard.
3. Fasten the VFD (`phosphor-vfd.png`). It hangs on four wooden blocks, one at each of its mounting holes; the board is
   screwed on with M3 and can be taken off again.
   - Glue four layers to a block each time, in the order of their last number: 1 to the front (the shorter one), 2 with
     the hexagonal hole, 3, 4 to the VFD. Put an M3 nut into layer 2 and a screw through while the glue dries, so that
     the holes line up. No glue on the nut.
   - Fit the encoder into the panel first: the VFD covers it later.
   - Screw the blocks loosely onto the VFD, from behind: M3 × 12, the board, 1.5 to 2 mm of washers, the block. Long side of the
     block towards the middle (above and below the encoder). The glass must end 0.3 to 0.5 mm below the front of the
     blocks: lay a ruler across them and choose the washers to suit. Then tighten gently.
   - Switch the VFD on with every dot lit, glue on the front of the blocks, lay it on the panel from behind and shift it until the
     picture sits in the middle of the window. Weigh it down until it is dry. No glue on the glass.
4. Glue the lower front and the VFD panel onto the sides: the finger joints (the front has some with the floor too) line
   them up. Try it dry first. Between the two plates and at the top edge there is only a plain glued edge; a fine gap
   stays on the outside at the bend.
5. Push the two brackets into the back panel and glue them. Screw the DAC onto 3 mm standoffs, parts to
   the middle, RCA to the back. Screw the ESP32's perfboard (see below) upright onto its bracket, 3 mm spacers, parts to
   the middle. Screw the antenna socket into the hole at the top (seen from behind on the left) and plug its cable into
   the ESP32. Check the wire bridge on the module first, see [Antenna](#antenna).
6. The charger stands on the floor, in the gap of the back rings under the DAC (`phosphor-charger.png`):
   - Charger base, on it the USB riser (20 × 14 mm), on that the USB-C socket board, socket to the back. Two screws M2.5 × 16 from below
     through floor, base, riser and board, nuts on top. A little glue under base and riser; the screws line everything up.
   - Solder the wires to the socket board from above before that and lead them up or to the side: the speaker's
     magnet is right in front of it. Stick insulating tape onto the magnet there.
   - Stick the HW-775 beside it onto the base with 1 mm foam tape, its button in the small hole of the back. Glue the
     small wooden stop (20 × 5 mm) onto the base right in front of it, or the button pushes the board off its tape.
   - Stick the VFD's capacitor to the side wall behind the DAC bracket.
   - Stick four rubber feet under the floor, thicker than the screw heads.
7. Stand the cell on the floor against the side wall, wires up, one strip of soft double-sided foam tape to the side wall and thin foam
   around it, so that it cannot move when the case is carried.
   **Only loosely**: never clamp it, and no screw may point at it. The back has no screws near it for this reason.
8. Speaker, VFD, encoder, cell and charger stay in the body; ESP32, amp and DAC are on the back. Give these wires plugs and about 15 cm
   of slack, so that the back can be laid down beside the case.
9. Screw the back panel onto the rings with 6 screws M3 × 10, not longer. Put thin foam tape (1 mm at most) all around on the
   ring against rattling and against air getting out: the speaker needs the closed box for its bass. Tighten gently.

## Screws
- VFD: 4 × M3×12, 4 nuts, M3 washers (about 3 per hole)
- Speaker: 4 × M3×8, 4 nuts, washers (1 mm per hole)
- Back: 6 × M3×10 with flat or pan heads, 6 nuts
- DAC: 4 spacers 3 mm with screws to suit; perfboard: 4 × M2×12, 4 spacers 3 mm, 4 nuts; USB-C socket board: 2 × M2.5×16 with nuts

## Perfboard
It carries the ESP32, the MAX98357A and the level shifter (`phosphor-boards.png`):
- Cut it to 60 × 78 mm along a row of holes. For the screws pick four grid holes 20 steps apart on the short side and
  27 on the long one, about 4.5 mm from each edge, and drill them out to 2.2 mm for M2 (the bracket has 2.6 mm holes).
  Page 1 of `phosphor-paper.pdf` shows the bracket 1:1: lay the board on it and check.
- ESP32 along the long edge at the back wall; beside it about 28 mm stay free. There the MAX98357A sits at the bottom and the level shifter above it.
- **MAX98357A**: solder its 7-pin header into the perfboard, that holds it. Its screw terminal for the speaker points to
  where the wires can leave. BCLK, LRC, DIN and SD (GPIO 7) go to the ESP32 on the perfboard; solder the two wires from
  OUT 5 V (VIN and GND) right to its pins. One amp with line out: see "One MAX98357A plus a stereo line out" in [the manual](../docs/manual.md).
- With socket strips the ESP32 can be unplugged; then it is about 21 mm high, and 4 mm are left to the magnet. Soldered in
  directly it is lower. Let wires leave flat to the side, not upwards towards the magnet.
- No 5 V for the VFD and the MAX98357A over the thin pads of the perfboard: only the ESP32 and the level shifter.
- **The cell stands right behind the bracket**: put the screws in from the cell's side, flat heads there, nuts on the
  perfboard, and stick 1 to 2 mm of foam over the heads. No screw tip may point at the cell.
- Solder joints below must stay shorter than the 3 mm spacers. The bracket is wood, so nothing can short there.

## Antenna
For an ESP32 module with a U.FL socket. There are two kinds:
- **Only a socket** (WROOM-1**U**): nothing to do.
- **A printed antenna and a socket**, as on the board used here: only one of them is connected, as delivered often the
  printed one. Then the antenna at the socket does nothing until the connection is moved: take it off the pads of the printed antenna and put
  it onto the ones of the socket, with a 0 Ω resistor or a tiny wire bridge. Bridge only one way, never both.

<img src="photos/antenna-bridge.jpg" width="420" alt="Close-up of the ESP32 module: wire bridge in the circle, U.FL socket below it">

In the circle: the wire bridge to the U.FL socket. The pad next to it (R6, towards the printed antenna) stays open. Other
boards have other pads and names, so follow the traces on yours. The pads are tiny: fine tip, little solder, and check
with a magnifying glass that nothing touches the metal shield.

The antenna folds flat against the back, below the top edge, and
cannot be seen from the front; turned up it stands above the case. Never run the board without it.

## Battery
Wired as in the [Regie panel](https://github.com/Jan1503/regie-panel/tree/main/case): socket board to VIN and GND, cell to
BAT+ and GND, wires at least 0.5 mm² and short. Compare the pads with the print on your own board.
- **From OUT 5 V three separate pairs of wires**: to the VFD, to the MAX98357A and to the ESP32's 5 V pin. Not through
  the ESP32. A capacitor of about 1000 µF at the VFD helps with its start (twice its 0.7 A for a moment).
- **On and off with the HW-775's button** through the hole in the back: by the IP5306's data sheet one press switches
  the 5 V on, two short ones within a second switch them off. Not tried here yet.
- It runs for an estimated 2.5 to 3 hours: the VFD alone takes 0.55 A, even when dark.
- **Never plug USB into the ESP32 while the battery feeds it.** That is why its sockets are not reachable from outside;
  updates go over Wi-Fi.
- Before closing it for good: VFD on and cell charging for an hour, then feel the cell and the HW-775. The cell should
  stay below 45 °C while charging. There are no air holes, as they would cost bass.
