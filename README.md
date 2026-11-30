# verpixeld speaker (ESP32-S3-Zero)

A small Wi-Fi speaker for verpixeld: PixTone sound in stereo on two MAX98357A (or mono on one), an optional
Noritake GU128X64-800B VFD for title, artist, time, spectrum, volume and clock, and a rotary encoder. verpixeld treats it like every audio
panel; it reports `"screen":1` (or 0 without the VFD), so verpixeld sends it no pictures, covers or lists.

## Wiring (ESP32-S3-Zero, top view, USB-C up)

```
            USB-C
 5V   o  [B]  [R]  o  TX
 GND  o            o  RX
 3V3  o            o  13  VFD /RESET  (via level shifter -> CN1 26)
 1    o  ENC CLK   o  12  VFD C/D     (-> CN1 19)
 2    o  ENC DT    o  11  VFD /CSS    (-> CN1 23)
 3    o  ENC SW    o  10  VFD RXD     (-> CN1 15)
 4    o  MAX BCLK  o  9   VFD SCK     (-> CN1 21)
 5    o  MAX LRC   o  8
 6    o  MAX DIN   o  7   MAX SD (mono with one amp only)
```

- **Two MAX98357A (stereo, default):** both on VIN 5 V, GND, BCLK 4, LRC 5, DIN 6 in parallel. Each picks its
  channel by the voltage on its own SD pin (above 1.4 V left, 0.77 to 1.4 V right, below that the mix), set
  with a resistor at the amp; GPIO 7 stays free. The web page has a left/right test tone.
- **One MAX98357A (mono):** untick "Stereo" on the web page; SD on GPIO 7, which switches the amp off after
  2 s of silence.
- Speaker wires to + and − of each amp; never − to GND (bridged output). Two amps at full volume and the VFD
  together want a 5 V / 3 A supply. Feed everything from that supply, not from the S3's USB: the VFD's
  switch-on current made the S3 restart and the Wi-Fi weak.
- **Rotary encoder** (KY-040 or bare): CLK 1, DT 2, SW 3, `+` to 3V3, GND. A bare encoder needs nothing
  else (internal pull-ups); the KY-040 board has its own.
- **VFD:** see [../noritake_test/README.md](../noritake_test/README.md): jumper J2, level shifter, own 5 V supply,
  common GND.

## First start

Without saved Wi-Fi (or with BOOT held for 3 s while it starts) the board opens the access point
`verpixeld-speaker-xxxx`. Join it with a phone; the page at http://192.168.4.1 scans for networks and
saves yours. Alternatively on the serial console: `wifi <ssid> <password>`.

Then add the board's address in verpixeld (Settings -> Audio -> Panels) and tick "Sound". The idle screen
shows the address while verpixeld has not been seen.

## Use

| Encoder | Action |
|---|---|
| turn | volume (2 per detent, 4 when turned quickly) |
| press | play / pause |
| hold 0.7 s | mute on/off |
| press + turn | next / previous |

LED: blue blinking = Wi-Fi set-up, blue = connecting, red = no verpixeld, green = ready, white = playing.

Display: title (marquee), artist and station (verpixeld sends "Artist - Title · Station"), time and bar, spectrum from the sound that plays, volume,
clock. Volume changes show large for 1.5 s. After 5 s without sound: a dimmed clock that moves by a pixel
every 3 minutes (burn-in). The spectrum sits on the worn bottom area of the used glass.

## Web page and update

`http://<ip>:5000/`: status, volume, jitter cushion, VFD on/off, brightness and clock, encoder steps and
direction, Wi-Fi, name, firmware upload, restart. `/status` is what verpixeld reads.

```powershell
curl.exe -H "Expect:" --data-binary "@_build/verpixeld_speaker/verpixeld_speaker.ino.bin" http://<ip>:5000/update
```

## Serial console (115200)

`h` help, `s` status, `wifi <ssid> <pw>`, `vol <n>`, `mute`, `vfd on|off`, `vfdb <0..15>`, `vfdk <kHz>`,
`enc <steps> [r]`, `cush <ms>`, `stereo on|off`, `tone l|r|lr`, `dup <ms>`, `name <name>`, `reboot`.
Open it without a reset: `python -m serial.tools.miniterm COM3 115200 --dtr 0 --rts 0` (most monitors toggle
DTR/RTS, which restarts the S3 over USB).

## Sound path

PixTone datagrams (7.5 ms, 48 kHz stereo) go into a 682 ms stereo ring at the place their sample index says,
so a late packet still fills its gap. The board asks verpixeld for a second copy of every packet (`"dup":1`,
`"dupms"`, default 45 ms later, 0 to 225 ms on the web page); the copy fills what Wi-Fi lost, if it comes
before that spot plays. `/status` counts gaps, gaps filled by copies, copies and packets that came too late. A stream starts once the
ring holds the jitter cushion (100 ms, `cush`); every underrun after the first 3 s adds 30 ms, up to 300 ms;
more than 120 ms above the target is dropped from the old end. Lost packets (by sample index) are filled
with silence so the timing holds; drift between verpixeld and the I2S clock is held by dropping or
repeating one sample per 5 ms block while the average fill is off by more than 15 ms. Wi-Fi power save is
off. In mono with one amp, the amplifier is switched off after 2 s of silence.

## Build

```powershell
arduino-cli compile --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=4M" --output-dir _build/verpixeld_speaker verpixeld_speaker
arduino-cli upload -p COM3 --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=4M" --input-dir _build/verpixeld_speaker verpixeld_speaker
```

Needs the U8g2 library. Opening the serial port resets the S3 (USB CDC), that is normal.
