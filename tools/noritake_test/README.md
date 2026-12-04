# Noritake GU128X64-800B test (ESP32-S3-Zero)

Test firmware for the VFD on the serial interface, as a first step towards the display on the ESP32 speaker.

## Before wiring

- Power off. Put a jumper cap on **J2** (serial). J1 stays open.
- Remove the old parallel wiring.

## Wiring with the TXS0108E board (VA 3.3 V, VB 5 V)

| ESP32-S3-Zero | TXS0108E A side | TXS0108E B side | Noritake |
|---|---|---|---|
| 3V3 | VA | | |
| 3V3 | OE | | |
| 5V | | VB | CN2 pin 1 (5 V) |
| GND | GND | | CN2 pin 3, CN1 pin 2 |
| GPIO 9 | A1 | B1 | CN1 pin 21 (SCK) |
| GPIO 10 | A2 | B2 | CN1 pin 15 (RXD) |
| GPIO 11 | A3 | B3 | CN1 pin 23 (/CSS) |
| GPIO 12 | A4 | B4 | CN1 pin 19 (C/D) |
| GPIO 13 | A5 | B5 | CN1 pin 26 (/RESET) |

Where the pins are on the S3-Zero (top view, USB-C up; from the mischianti.org pinout):

```
            USB-C
 5V   o  [B]  [R]  o  TX  (43)
 GND  o            o  RX  (44)
 3V3  o            o  13  -> A5  /RESET
 1    o            o  12  -> A4  C/D
 2    o            o  11  -> A3  /CSS
 3    o            o  10  -> A2  RXD
 4    o            o  9   -> A1  SCK
 5    o            o  8
 6    o            o  7
```

B = BOOT button, R = RESET. GPIO 14-16 are small pads inside the right row, 17/18/38-45 pads on the back.

CN2 pin 2 (factory test) stays free. CN1: pin 1 is at the triangle; all even pins are GND (a continuity
beeper against CN2 pin 3 finds the even row). Keep the signal wires short (< 15 cm).

**Fallback, BSS138 board (4 channels):** LV = 3V3, HV = 5V, LV1..LV4 = GPIO 9..12, HV1..HV4 = CN1 21, 15,
23, 19. /RESET (CN1 26) through 10 kΩ to 5 V. Then use `c 500`.

**Power:** the display draws about 0.75 A (twice that for a moment at switch-on), all through the USB-C
port of the S3. If the board resets when the display starts, feed the display's 5 V straight from the
power supply instead.

## Build and flash

```powershell
arduino-cli compile --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=4M" --output-dir _build/noritake_test noritake_test
arduino-cli upload -p COMx --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=4M" --input-dir _build/noritake_test noritake_test
```

Needs the U8g2 library (drawing only; the bytes go out through the sketch's own transfer).

## Use

LED blue = starting, green = running. The display starts with every dot on; the BOOT button (or `t`)
steps through: all on, test card (clock, frame time), "now playing" demo (marquee, time bar, spectrum).

Serial monitor 115200: `h` help, `b 0..15` brightness (0 = 100 %), `c <kHz>` clock (start 500, up to
5000), `bb` software clock (default) <-> hardware SPI, `f <ms>` frame time of the demo, `i` init again,
`s` status. The hardware SPI block did not work with the display; the software clock does (500 kHz =
18.6 ms per frame, 2 MHz = 5.9 ms).

## If the glass stays dark

1. 5 V on CN2 pin 1? J2 shorted? OE on the level shifter at 3.3 V?
2. `c 100` (slow clock). Works then: the level shifter or the wiring does not keep up; solder the adapter
   at CN1, all even pins to GND, or use a 74HCT245.
3. Still dark: check CN1 pin numbering (even pins are GND).
