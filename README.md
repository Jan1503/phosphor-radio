<p align="center"><img src="case/photos/front.jpg" width="640" alt="Phosphor in its wooden case: VFD and knob on the slanted panel, speaker below"></p>

<h1 align="center">Phosphor</h1>

<p align="center"><b>A Wi-Fi radio and speaker with a glowing vacuum-fluorescent display, on an ESP32-S3.</b><br>
Internet radio · music from the NAS (DLNA) · podcasts · AirPlay from iPhone, iPad and Mac · alarm clock · a speaker for <a href="https://github.com/Jan1503/verpixeld">verpixeld</a></p>

---

Phosphor plays what you send it and shows it on a Noritake 128×64 VFD, the blue-green glass of old hi-fi
gear: title and artist, the cover or the station's logo, VU needles, a spectrum, Pioneer-style animations.
One rotary encoder does everything; a web page on the board does the rest.

<p align="center">
<img src="docs/img/splash.png" width="270" alt="The start screen"> <img src="docs/img/playing.png" width="270" alt="Now playing"> <img src="docs/img/vu.png" width="270" alt="VU needles">
</p>

## The case

Laser-cut from 3 mm wood, 164 × 163 × 72 mm, with a full-range speaker, a battery charged over USB-C, line out and a
Wi-Fi antenna. Cutting files, drawings, parts and assembly steps are in [case](case/README.md).

<p align="center">
<img src="case/photos/playing.jpg" width="270" alt="Playing a station"> <img src="case/photos/back.jpg" width="234" alt="The back: antenna, line out, USB-C"> <img src="case/photos/inside.jpg" width="320" alt="Inside, the back panel taken off">
</p>
<p align="center">
<img src="case/photos/room.jpg" width="262" alt="On the sideboard, with a spectrum on the display"> <img src="case/photos/clock.jpg" width="262" alt="Clock with date and weather"> <img src="case/photos/search.jpg" width="262" alt="Searching for a station with the knob">
</p>

**Using an external antenna?** Many N16R8 boards have a printed antenna and a U.FL socket, and only one of them is
connected. Look [here](case/README.md#antenna) for the wire bridge that switches to the socket.

## What it does

| | |
|---|---|
| **Internet radio** | Thousands of stations from [radio-browser.info](https://www.radio-browser.info): favorites, recently played, Top Germany, genres, and a search by letter wheel as on old tuners. MP3, AAC, OGG, FLAC. |
| **Music** | The music on your NAS through its DLNA media server (MiniDLNA, Jellyfin, ...): folders, search, play all, shuffle, album art, seeking. Goes on where it was after a power cut. MP3, AAC, FLAC, OGG. |
| **Podcasts** | RSS feeds added on the web page: the episodes newest first, with the show's picture; they seek and resume like tracks. |
| **AirPlay** | Shows up in the AirPlay list of iPhone, iPad and Mac (AirPlay 1 / RAOP, ALAC). Song, artist, cover and time from the phone; volume both ways; play/pause and next from the knob. |
| **Tidal** (experimental, not supported) | Your own tracks, albums, playlists and artists with a Tidal subscription, and a search. Unofficial and off until you set it up: [read this first](#tidal-experimental-not-supported). |
| **verpixeld** | Still the speaker it started as: [verpixeld](https://github.com/Jan1503/verpixeld) finds it like its other audio boards and streams to it ([PixTone](https://github.com/Jan1503/pixtone) over UDP), with title, clock and the wall visualizer. |
| **Display** | 7 views (now playing, VU needles, LED meter, spectrum, scope, goniometer, big clock) and 6 animations that take over after a few quiet minutes, plus Christmas and New Year (with a countdown), by themselves on 24 and 31 December if you like. Burn-in aware: nothing stands still for long. |
| **Clock and alarm** | Two alarms with fade-in (station, music or beep), snooze, sleep timer that fades out over 5 minutes, a dim standby clock, the weather from open-meteo.com on the idle clocks. |
| **Smoke alarm** | With verpixeld and Home Assistant: a smoke detector going off takes over everything, with the room on the display and loud beeps. An extra, no replacement for the detectors. |
| **Songs played** | The last 40 titles with the time, from the radio and from AirPlay: "what was that song?" |
| **Sound** | Stereo on two MAX98357A (or one amp, mono), bass and treble, balance, a stereo line out via PCM5102A; the speaker can be switched off for line out only. |
| **Web page** | Everything above from a browser, plus Wi-Fi set-up, firmware update, `/status` JSON. |

## Gallery

| Views | | |
|:-:|:-:|:-:|
| ![LED meter](docs/img/ledmeter.png) | ![Spectrum](docs/img/spectrum.png) | ![Big clock](docs/img/clock.png) |
| LED meter | Spectrum | Big clock |
| ![Scope](docs/img/scope.png) | ![Goniometer](docs/img/gonio.png) | ![Now playing](docs/img/playing.png) |
| Scope | Goniometer | Now playing |

| Animations | | |
|:-:|:-:|:-:|
| ![Dolphins](docs/img/dolphins.png) | ![Mountains](docs/img/mountains.png) | ![City](docs/img/city.png) |
| Dolphins | Mountains | City |
| ![Underwater](docs/img/underwater.png) | ![3D spectrum](docs/img/spectrum3d.png) | ![Race track](docs/img/racetrack.png) |
| Underwater | 3D spectrum | Race track |
| ![Christmas](docs/img/christmas.png) | ![Countdown](docs/img/countdown.png) | ![New Year](docs/img/newyear.png) |
| Christmas | The last minute of the year | New Year |

| Menu | | |
|:-:|:-:|:-:|
| ![Carousel](docs/img/menu_carousel.png) | ![Radio menu](docs/img/menu_radio.png) | ![Songs played](docs/img/menu_songs.png) |
| The carousel | Radio | Songs played |

All pictures are the board's own frame buffer (`GET /screen`), drawn as the glass shows it.

## Hardware

| Part | Notes |
|---|---|
| ESP32-S3 **N16R8** (DevKitC-1 style, 16 MB flash, 8 MB octal PSRAM) | Everything. The **ESP32-S3-Zero** (4 MB, no PSRAM) builds too, as a verpixeld speaker without radio and AirPlay. |
| Noritake **GU128X64-800B** VFD | Serial mode (jumper J2), via a level shifter; own 5 V. Bring-up sketch in [tools/noritake_test](tools/noritake_test). |
| 2× **MAX98357A** I2S amps | Stereo (left/right set by a resistor on SD), or one amp in mono. |
| PCM5102A (optional) | Line out, in parallel on the same I2S lines. |
| Rotary encoder with push button | KY-040 or bare. |
| 5 V / 3 A supply | Amps and VFD together; not from the S3's USB. |

Pins, wiring and the details are in the [manual](docs/manual.md#boards).

## The knob

| | Playing | Menu |
|---|---|---|
| turn | volume | choose |
| click | play / pause (ends an animation first) | open, switch, start |
| double click | mute | |
| press + turn | next / previous (station, song) | |
| hold 0.6 s | menu | back |
| hold 3 s | standby | |

## Build and flash

Arduino ESP32 core 3.0.x with the libraries **U8g2**, **ESP32-audioI2S** 3.0.13 and **ArduinoJson** 7.

```powershell
# ESP32-S3-N16R8 (radio, AirPlay, pictures)
arduino-cli compile --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB" --output-dir _build/phosphor_n16r8 phosphor
arduino-cli upload -p COM7 --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB" --input-dir _build/phosphor_n16r8 phosphor
```

```powershell
# later updates over Wi-Fi
curl.exe -H "Expect:" --data-binary "@_build/phosphor_n16r8/phosphor.ino.bin" http://<ip>:5000/update
```

A new firmware runs on probation: if it crashes or hangs in its first minute, the board goes back to the
one before.

## First start

Without saved Wi-Fi (or with the knob held for 3 s at start, or by the menu: Setup, "Wi-Fi network") Phosphor opens the access point `phosphor-xxxx`.
Join it with a phone; the page at http://192.168.4.1 saves your network. Then open `http://<ip>:5000/`.
For the weather, enter a town under Display, "Weather for".

Phosphor remembers several networks and takes the one that is there. Networks with a sign-in page (guest, hotel,
company) work too: you accept the page with a phone, [through Phosphor's connection](docs/manual.md#first-start).

## Tidal (experimental, not supported)

> [!WARNING]
> This is a private experiment, not a Tidal product: not affiliated with, approved or supported by Tidal. It uses the
> unofficial interface of Tidal's apps. Tidal's
> [developer terms](https://developer.tidal.com/documentation/guidelines/guidelines-developer-terms) keep full tracks
> to its own players, so using it may break your contract with Tidal and cost you the account. It may stop working any
> day. There is no support for it; use it at your own risk.

It needs a paid Tidal subscription and a client ID with its secret. **Neither is in this repository or in the firmware,
so please do not ask for them or post them in an issue.** For the unofficial interface itself see the
[python-tidal](https://github.com/EbbLabs/python-tidal) project, which is independent of this one. Streams with copy
protection are not played, and nothing is saved or downloaded.

In our tests Tidal sent AAC 320 kbit/s, also when asked for FLAC. Set-up and limits are in the
[manual](docs/manual.md#tidal-n16r8-only-experimental-not-supported).

## As a verpixeld speaker

Add the board's address in verpixeld (Settings → Panels) and switch "Sound" on; with several walls choose the one whose sound it plays. Phosphor answers
verpixeld's `GET /status` as `"kind":"verpixeld-audio"`, `"board":"esp32-speaker"`, `"screen":1`, so
verpixeld sends it sound, title, clock and its lists; "Source" in the menu switches between verpixeld and
the radio. AirPlay takes over while a phone plays and gives back when it stops.

## Web endpoints

| | |
|---|---|
| `/` | the web page |
| `/status` | state as JSON (what verpixeld reads) |
| `/screen` | the display as a PBM picture (128×64) |
| `/history` | the songs played, JSON |
| `/preview?n=` | shows a view or animation for 10 s, nothing saved |
| `/splash` | the start screen once more |
| `/pic?url=&name=` | a station's logo as the display gets it |
| `/airplaylog` | the last AirPlay events |
| `/nets` | the remembered Wi-Fi networks, JSON without passwords; POST `first=<i>`, `del=<i>`, `signin=1\|0` |
| `/update` | firmware upload (POST) |

## How it is built

Two cores: the sound path (I2S, jitter buffer, tone controls) and the display run
on core 1, Wi-Fi, the web page, AirPlay's RTSP and the picture decoder on core 0. JPEG and PNG covers and
logos are decoded with the decoders in the ESP32-S3's ROM (TJpgDec, miniz), reduced to 32×32 and dithered;
TLS keeps its buffers in PSRAM, so HTTPS works while a station plays. The VFD is driven over a software
serial clock at 2 MHz from a full frame buffer (U8g2), repaired every 5 s against disturbed bytes.

More in the [manual](docs/manual.md): AirPlay in detail, the radio, the sound path, the serial console.

## Credits

- ALAC decoder: David Hammerton's `alac.c` (as in shairport-sync), MIT-style licence in the file's header.
- [ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S) (GPL-3.0) for the radio streams,
  [U8g2](https://github.com/olikraus/u8g2), [ArduinoJson](https://arduinojson.org).
- [python-tidal](https://github.com/EbbLabs/python-tidal) as the reference for Tidal's unofficial interface (no code taken over).
- Stations: [radio-browser.info](https://www.radio-browser.info); weather: [open-meteo.com](https://open-meteo.com).

## License

[GPL-3.0](LICENSE), as ESP32-audioI2S, which Phosphor links for the radio. `phosphor/alac.c` keeps its own
MIT-style licence (see its header), which the GPL allows.

Phosphor grew out of [verpixeld-audio](https://github.com/Jan1503/verpixeld-audio), where its history
up to version 0.8 lives as `verpixeld_speaker`.
