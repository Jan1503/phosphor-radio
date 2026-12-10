# Phosphor case (3 mm wood)

Outside 164 × 163 mm, 110 mm deep at the bottom and about 83 mm at the top. The lower front with the speaker is
upright; the VFD panel above it leans back 20°. Parts overview: `phosphor-sheets.png`, assembly: `phosphor-exploded.png`.
All dimensions are at the top of `phosphor_case.py`; after a change run `python phosphor_case.py`.

## Measure before cutting
| What | assumed | variable |
|---|---|---|
| Wood thickness | 3.0 mm (measured) | `T` |
| VFD: middle of the display = middle of glass and board | yes | `VFD_WINDOW` |
| VFD: parts and plugs behind the board | at most 10 mm checked, there is more room further back | |
| Encoder: width × height, depth behind the front | 19 × 26 mm (KY-040), 12 mm, must stay below the glass height (13 mm) | `KNOB_PCB` |
| Encoder thread | M7 | `KNOB_D` |
| Speaker: magnet diameter, mounting depth | at most 74 mm, 44 mm | |
| DAC: hole spacing | 43 × 43 mm (the front two are slots) | `DAC_HOLES` |
| DAC: centers of RCA, jack, RCA | not measured, so one shared slot of 38 × 14 mm | `DAC_SOCKETS` |

Once the socket centers are measured, enter them in `DAC_SOCKETS`: that turns the slot into three round holes.

Then print `phosphor-paper.pdf` at 100 % ("Actual size") on A4, measure the 100 mm line and lay the VFD, encoder,
speaker and boards on it.

## LightBurn
Import the SVG and turn on "Cut inner shapes first" (other parts lie inside the rings).
The dimensions are nominal: set the cut width as "Kerf Offset". Cut `fit-test.svg` first and change the kerf offset
until parts A and B fit tightly together without a hammer.

## Assembly
1. Glue bottom, top and sides. Glue in the two rear rings; the rear one sits 3 mm below the edges (use the back
   panel as a gauge, but do not glue it).
2. Glue the two speaker rings onto the lower front from the inside. Screw the speaker on with 2.9 × 9.5 wood screws;
   pre-drill with 1.5 mm and check that the screw does not come through the front.
3. Glue four VFD parts on top of each other each time: a strip on the left (L1-L4), and on the right a block above
   (R1a-R4a) and one below the encoder (R1b-R4b). That gives 12 mm. Fit the encoder, switch the VFD on, line it up
   behind the window and glue the blocks. Screw the VFD on with small wood screws, with washers to get a good 13 mm,
   so the glass does not press against the wood.
4. Glue the lower front and the VFD panel onto the edges of the sides. A fine gap stays on the outside at the bend.
5. Push the shelf (DAC) and the holder (ESP32) into the back panel and glue them. Screw the DAC onto 3 mm standoffs,
   RCA to the back. Fix the ESP32 upright to the holder with cable ties, USB-C towards the slot. Stick the MAX98357A
   next to it.
6. Screw the back panel onto the rings with 8 wood screws 2.9 × 9.5, with thin foam tape in between against rattling.
