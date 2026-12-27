# Phosphor manual (ESP32-S3-N16R8 / ESP32-S3-Zero)

The details behind the [README](../README.md). Phosphor started as a Wi-Fi speaker for verpixeld and is still one: PixTone sound in stereo on two MAX98357A (or mono on one), an optional
Noritake GU128X64-800B VFD for title, artist, time, spectrum, volume and clock, and a rotary encoder. verpixeld treats it like every audio
panel; it reports `"screen":1` (or 0 without the VFD), so verpixeld sends it no pictures, covers or lists.

## Boards

One firmware for two boards; the build picks the pins (`Board.h`): with octal PSRAM (`PSRAM=opi`) it is the
**ESP32-S3-N16R8** DevKitC-1 style board (16 MB flash, 8 MB PSRAM, U.FL antenna socket on the module, [connected by a wire bridge](../case/README.md#antenna)), else
the **ESP32-S3-Zero**.

| Function | N16R8 GPIO | S3-Zero GPIO |
|---|---|---|
| Encoder CLK / DT / SW | 16 / 17 / 18 | 1 / 2 / 3 |
| I2S BCLK / LRC / DOUT (MAX98357A and PCM5102A in parallel) | 4 / 5 / 6 | 4 / 5 / 6 |
| MAX98357A SD (one amp only) | 7 | 7 |
| PCM5102A XSMT (soft mute; SCK, FMT to GND) | 15 | - (XSMT to 3V3) |
| VFD SCK / RXD / /CSS / C/D / /RESET (via level shifter) | 9 / 10 / 11 / 12 / 13 | same |
| RGB LED | 48 | 21 |
| optional keys: source / favorite (to GND) | 1 / 2 | - |
| optional: battery voltage / charger plugged in / power off ([Battery](#battery-n16r8-only-optional-parts)) | 8 / 14 / 21 | - |

On the N16R8 use the USB-C marked **USB** (native) for flashing and the serial console. GPIO 35-37 are the
octal PSRAM; leave them alone.

**Safe updates:** a new firmware (Wi-Fi or USB) runs on probation; only after 60 s with the sound and display
tasks alive (watchdog), Wi-Fi connected and more than 24 KB of internal RAM free is it kept ("fw": "confirmed" in `/status`). A crash or hang before that and the board
starts the firmware before again. Info in the menu shows the last start reason (power, crash, watchdog,
brown-out) and free memory.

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
 6    o  MAX DIN   o  7   MAX SD (one amp only)
```

- **Two MAX98357A (stereo, default):** both on VIN 5 V, GND, BCLK 4, LRC 5, DIN 6 in parallel. Each picks its
  channel by the voltage on its own SD pin (above 1.4 V left, 0.77 to 1.4 V right, below that the mix), set
  with a resistor at the amp; GPIO 7 stays free. The web page has a left/right test tone.
- **One MAX98357A (mono):** untick "Stereo" on the web page; SD on GPIO 7, which switches the amp off after
  2 s of silence.
- **One MAX98357A plus a stereo line out (PCM5102A):** keep "Stereo" ticked and put SD on GPIO 7. The amp
  plays the (L+R)/2 mix its own SD resistor selects (Adafruit board: 1 MOhm to Vin; other boards check),
  the line out gets stereo. GPIO 7 only pulls SD low (amp off) or lets it go, never drives it high (that
  would be the left channel alone). "Speaker" off in the Sound menu leaves the line out alone.
- Speaker wires to + and − of each amp; never − to GND (bridged output). Two amps at full volume and the VFD
  together want a 5 V / 3 A supply. Feed everything from that supply, not from the S3's USB: the VFD's
  switch-on current made the S3 restart and the Wi-Fi weak.
- **Rotary encoder** (KY-040 or bare): CLK 1, DT 2, SW 3, `+` to 3V3, GND. A bare encoder needs nothing
  else (internal pull-ups); the KY-040 board has its own.
- **VFD:** see [../tools/noritake_test/README.md](../tools/noritake_test/README.md): jumper J2, level shifter, own 5 V supply,
  common GND.

## First start

Without saved Wi-Fi (or with the knob or BOOT held for 3 s while it starts) the board opens the access point
`phosphor-xxxx`. Join it with a phone; the page at http://192.168.4.1 scans for networks and
saves yours. Alternatively on the serial console: `wifi <ssid> <password>`.

**Several networks:** up to 8 are remembered (web page, Wi-Fi; "Only remember" takes one in without changing to it,
so the office's can be entered at home). At the start, and after 20 s without a connection, the first one of the list
that is there is taken; "First" moves one up, connecting by hand does too. Passwords are kept unencrypted on the board
and never shown.

On the board itself: hold the knob, Setup, "Wi-Fi network". A click on a known network changes to it (with a restart);
"New, by phone" opens the access point `phosphor-xxxx` as at the first start, and goes back to the known networks if
no phone joins within 5 minutes. The menu works without a connection too.

**Networks with a sign-in page** (captive portal: hotel, company, guest Wi-Fi where a box has to be ticked first): the
board has no browser, so a phone does it through the board's connection.

1. Phosphor finds such a page by itself after connecting and shows "Sign in by phone", an access point and a password.
2. Join that access point with a phone. Its sign-in page opens by itself, as it would in the network; else open
   `http://neverssl.com`. Accept it.
3. Phosphor notices within some seconds, closes the access point and is online.

The network remembers the board by its MAC address, as it remembers a phone. When the permission runs out, the display
asks again (looked at every 5 minutes, only in networks that had such a page). The access point closes after 15 minutes;
"Wi-Fi sign-in page" under Setup, or the button on the web page, opens it by hand. Whether a page is in the way, the
board learns from `connectivitycheck.gstatic.com/generate_204` (as Android does), asked after each connection. While the
access point is open its password is the only thing that keeps others out, and they would use the network in your name.

Not there: networks with a user name (WPA2-Enterprise) and pages that need an app. Guest networks often keep devices
apart: web page, AirPlay and verpixeld may then not reach the board, radio and Tidal do. If they do not, everybody
in that network can open the web page: it has no password. A quick sign-in only works where the owner allows it; in a
company, ask.

Then add the board's address in verpixeld (Settings -> Audio -> Panels) and tick "Sound". The idle screen
shows the address while verpixeld has not been seen.

## Use

**Now playing**

| Encoder | Action |
|---|---|
| turn | volume (2 per detent, 4 when turned quickly) |
| click | play / pause (radio: stop / play); during an animation it only ends the animation |
| double click | mute on/off |
| press + turn | next / previous (radio: next / previous favorite; music: next / previous track) |
| turn, a track paused | where it goes on: 10 s a detent, 1 min when turned quickly (shown on the bar); click = play from there |
| hold 0.6 s | menu |
| hold 3 s | standby |

**Menu:** a carousel of big animated symbols on top (Radio, Music, verpixeld, Alarm, Sound, Display, Setup; the
neighbours dithered at the edges): turn slides it, click opens. Inside: turn = choose, click = open /
switch / start, hold = back (out of the menu from the carousel). A value (bass, alarm time, ...) is edited
in place: click, turn, click again. The menu closes after 15 s (search: 40 s).

| Menu | What is in it |
|---|---|
| Radio (N16R8) | play/stop, Stations (favorites), Recent (the last 10), Search (letter wheel), Top Germany, Genres, Songs (the last 40 titles with the time, radio and AirPlay), save/remove the station, sleep timer |
| Music (N16R8) | the folders of a DLNA media server: open, play, play all, shuffle, Search (letter wheel), Podcasts (see "Music from the network") |
| verpixeld | verpixeld's favorites and radio lists, wall (layouts, on/off, visualizer, brightness), its sleep timer and alarm, playback (shuffle, repeat, remember song) |
| Alarm | the board's two alarms: on/off, time, days (every day, Mon-Fri, Sat-Sun, once), what wakes (last station, a favorite, Music: the folder that played last, a beep), volume, "Try it now" |
| Sound | bass (a bell at 80-250 Hz, "Bass at") and treble (shelf at 4 kHz), ±6 dB (a limiter at the output keeps a boost from clipping), balance, stereo/mono, speaker on/off (off = line out only), test tone left/right |
| Display | brightness, view (7, see below; never changes by itself), animation (off or one of the scenes), animation after (1-30 min without the knob while something plays), animations change (off, 1, 5, 15, 30 min), holiday anim. (on: Christmas and New Year by themselves on their days, see below), idle picture (clock, stars or the scenes in turn), darker at night, station logos (N16R8, off by default) |
| Setup | standby, power off, battery and charger (with the battery parts), Wi-Fi network (change, or a new one by phone), Wi-Fi sign-in page, IP, Wi-Fi, buffer, verpixeld seen, firmware, restart |

**Search (letter wheel):** as on old hi-fi tuners: turn = letter (OK, DEL, space, A-Z, 0-9, & - . '),
click = take it, hold = back. 1.2 s after the last letter the board asks radio-browser.info itself and
shows the first hit under the wheel; OK opens the list of stations found.

**Alarm (board's own, from NTP):** the sound fades in over 60 s and the display gets brighter with it.
While it rings: click = snooze 9 min, hold = off (the radio keeps playing), turn = volume. If the station
gives no sound within 20 s (no Wi-Fi, station gone) it beeps instead. Unheard, it stops after an hour.
With "Music" it plays the folder (album, podcast, search) that played last from its start, shuffled if
shuffle is on. **Sleep timer:** off, 15, 30, 60, 90 min; over its last 5 minutes the sound fades out
slowly, then standby (a track stops where it was: a click in the morning goes on from there). **Standby** (hold 3 s,
the sleep timer, Setup): the radio stops, amp and line out are muted, the display shows a dim clock with
the date and the next alarm, the group moving to a new place every 2 minutes. A click wakes it; the
radio plays again if it played before.

**Smoke alarm:** when a smoke, carbon monoxide or gas detector in Home Assistant goes off, verpixeld tells the
board (`VALR`, about once a second). It goes over everything, whatever plays: the display shows the room (or
the detector's name if it has no room in Home Assistant) at full brightness, the whole glass inverting, and the
speaker beeps three times every 3 s at a fixed level. Volume, mute, standby, night dimming and "Speaker" off do
not matter; radio, AirPlay and verpixeld's sound stay silent meanwhile. Click = beeps off, the picture stays.
Hold after that = back to normal on this board, until there is a new alarm. It ends by itself when the detectors
are clear, or when verpixeld has not been heard for 15 s. The line out beeps too. With the VFD switched off
in the settings verpixeld sends no alarm. The doorbell is not shown
here. Needs verpixeld of 2026-12-18 or later, with Home Assistant connected and the board in Settings > Panels.
**This board is only an extra; the detectors themselves are the alarm.**

The lists come from verpixeld as `VLST`/`VLSX` (it sends them to boards with `"screen":1` too), wall,
sleep and alarm from `VSET`; choices go back as panel keys (`VKEY`), as on the 3.5" board. With the wall
visualizer on, the speaker sends its spectrum (`VSPC`) while it plays.

LED: blue blinking = Wi-Fi set-up, blue = connecting, red = no verpixeld, green = ready, white = playing.

Display: title (marquee), artist and station (verpixeld sends "Artist - Title · Station"), time and bar, spectrum from the sound that plays, volume,
clock. Volume changes show large for 1.5 s. After 5 s without sound: a dimmed starfield with a drifting clock (or
a plain clock drawn a few pixels elsewhere every 3 minutes). The picture itself is never shifted: that
pushed the last column of text off the right edge. The spectrum sits on the worn bottom area of the used glass.
At the start the letters glow up dot by dot with a short flicker, as a tube that warms up. A new radio
station shows an FM dial for 1.8 s, its needle gliding to the station's place. From 22:00 to 7:00 the
display is darker (Display, "Darker at night").

**Pictures (N16R8):** Now playing shows a 32x32 picture at the top left, the text moves right of it. AirPlay:
the cover the phone sends (JPEG or PNG, stretched and dithered). Radio: the station's logo from radio-browser.info
(its favicon, found by stream URL, else by name; up to 4 candidates are tried), reduced to what stands out from
its border colour. Logos are off by default (Display, "Station logos"; web page). A logo shows only 30 s after tuning in and 20 s after each new song, then the mast again, so
it cannot burn into the glass. Logos are kept for the session (48 stations); a station without one is asked
again after 6 hours. TLS takes its buffers from PSRAM, so HTTPS icons load while a station plays.
`/pic?url=...&name=...` returns the logo as the display gets it (PBM), `/pic?cover=1` the cover.

**Weather:** web page, Display, "Weather for": a town (empty = none). open-meteo.com finds it once and gives the
temperature and a sign (sun, clouds, fog, rain, snow, thunder) every 15 minutes, no key. Shown on the idle
clock, the standby clock and under the stars' clock, not while something plays.

## Internet radio (N16R8 only)

The board plays internet radio on its own, without verpixeld: **Source** at the top of the menu switches
between verpixeld and Radio (the web page has the same two buttons). The radio uses the same sound path as
verpixeld (bass, treble, balance, volume, line out, all views); while it plays, verpixeld's sound is
ignored. Switching back to verpixeld stops the radio.

| Radio menu | What it does |
|---|---|
| Stations | your favorites (up to 40); click plays |
| Top Germany | the 40 most-played German stations from radio-browser.info |
| Genres | pop, rock, jazz, classical, electronic, chillout, hip-hop, 80s, news, oldies (radio-browser.info) |
| Stop / Play | the station that was chosen last |
| Save station / Remove station | the station that plays, to or from the favorites |

On the main screen with the radio: click = stop/play, press + turn = next/previous favorite. The display
shows the song (ICY title, mostly "Artist - Title"), the station, an antenna while it plays, codec and bit
rate. A station that played when the board went off plays again after the start (one that was stopped stays
stopped), but not after a crash or a
watchdog restart: then it stays stopped ("stopped after a ..." in Info), so a station that upsets the
decoder cannot restart the board again and again.

The web page lists the favorites (play, up, down, remove), adds a station by URL, and searches
radio-browser.info by name (play or add). It starts with eight German stations (Deutschlandfunk, NDR 2,
N-JOY, 1LIVE, SWR3, Radio Bob, FluxFM, Radio Paradise); they are saved in NVS once you change the list.

Decoder: [ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S) 3.0.13 (MP3, AAC and AAC+, FLAC,
Opus, Vorbis; HTTP and HTTPS; M3U/PLS playlists, HLS). Its input buffer (600 KB, 40 s of 128 kbit/s) lives
in PSRAM, so a Wi-Fi gap of several seconds is not heard. How it is wired in:

- The library gets I2S port 1 without pins; `audio_process_i2s` takes every decoded block into the
  board's own ring (`Player::pushFrames`), which waits while the ring holds more than 460 ms: the ring paces
  the decoder. No drift correction then; the cushion is 400 ms. The decoder runs above the display and the main
  loop (priority 3): next to an animation it came too late now and then, heard as short dropouts.
- I2S follows the stream's rate (44.1 or 48 kHz; verpixeld always 48 kHz).
- The decoder runs on CPU 1. On CPU 0 next to Wi-Fi, an AAC+ station kept CPU 0 so busy that its idle task
  starved and the task watchdog restarted the board (03.12.). If a station still cannot be decoded in real
  time (more than 8 underruns in 30 s with data waiting), it is stopped: "station too heavy".
- The 128 KB sound ring is in PSRAM: in internal RAM it left 4 KB for Wi-Fi with the radio running, and
  Wi-Fi went deaf (connected, but no ping).
- Measured 03.12.: MP3 128k (NDR 2, Radio Paradise 44.1 kHz), MP3 over HTTPS (Deutschlandfunk), AAC 192k,
  Opus and AAC+ play; with an HTTPS station about 90 KB of internal RAM stay free, 135 KB without.

`/radio` (GET) gives the radio's state and favorites (`derr`: decoder errors, `again`: M4A
connections opened again); POST `src=v|r`, `play=1`, `stop=1`, `fav=<i>`,
`url=...&name=...` (play), `add=1&name=...&url=...`, `del=<i>`, `move=<i>&d=-1|1`. On the serial console:
`radio <url>`, `radio fav <n>`, `radio stop`, `radio v`, `radio top`, `radio tag:jazz`, `radio name:ndr`,
`mem`.

## Music from the network (DLNA, N16R8 only)

Phosphor plays the music on a NAS or a PC through a DLNA / UPnP media server: MiniDLNA (ReadyMedia),
Gerbera, Jellyfin with its DLNA plugin, a router's or NAS's own media server. It browses the server's
folders, plays a track and the ones after it in the folder, in order or shuffled, with the album art as the
cover and the track's time and bar on "now playing".

**Server.** Menu, Music: the first time the board looks for media servers (SSDP); one found is taken at
once, several are listed to choose from. Where the search finds nothing (a server in a container without
host networking, another subnet), type its address on the web page under "Music": `192.168.1.5:8200`
(MiniDLNA's `/rootDesc.xml` is tried) or the full URL of the server's description. The choice is kept;
"Server" at the end of the top folder looks again.

**MiniDLNA on a NAS (Docker / TrueNAS custom app)**, the music folder read-only:

```yaml
services:
  minidlna:
    image: vladgh/minidlna:latest
    container_name: minidlna
    network_mode: host            # SSDP (UDP 1900 multicast) only works with host networking
    restart: unless-stopped
    environment:
      - PUID=568                  # the user that may read the music (TrueNAS "apps": 568)
      - PGID=568
      - TZ=Europe/Berlin
      - MINIDLNA_FRIENDLY_NAME=NAS Music
      - MINIDLNA_MEDIA_DIR=A,/media/music   # A = audio only
      - MINIDLNA_INOTIFY=yes      # new files show up by themselves
    volumes:
      - /mnt/pool/Media/Music:/media/music:ro
      - /mnt/pool/apps/minidlna:/minidlna   # its database (cache), log
```

MiniDLNA's top folder offers "Browse Folders" (the folders as they are on the disk, works without tags)
next to Artist, Album, Genre (from the tags). Album art: `cover.jpg` / `folder.jpg` in the album's folder
or a picture in the file; JPEG (baseline) and PNG are decoded.

**Menu, Music:** turn = choose, click = open a folder / play a track (and the folder's tracks after it),
hold = one folder up (at the top: back to the carousel). "Play all" and "Shuffle all" on top of a folder
with tracks; "Next page" / "Previous page" for folders of more than 40 entries; "Shuffle" (kept) at the
top folder. While a track plays: click = pause / go on, press + turn = next / previous track. At the end of
a folder it stops (in order, the folder's next page plays on).

**Seeking:** pause, turn (10 s a detent, a minute when turned quickly; the bar shows where), click: it
goes on from there. On the web page: -1 min, -10 s, +10 s, +1 min. MP3, FLAC, WAV and M4A (AAC) jump at once
(the board asks the server for the file from that byte, HTTP Range); OGG, and an M4A without its table in front, are
decoded up to there, a few times faster than they play.

M4A (AAC) always comes through a small proxy on the board: it reads the file's table and gives the decoder each
frame with its own header (ADTS). Fed with the bare file, the decoder lost its place now and then and went on with
errors. A connection lost on the way is opened again at the right frame.

**Goes on where it was:** what plays is noted every 30 s (the folder, the track, the second). After a power
cut, a reset or an update the track goes on there by itself (not after a crash: then it waits for a click).
After a stop or standby a click on the main screen goes on where it stopped.

**Search:** "Search" at the top folder opens the letter wheel; OK, then "Artists", "Albums" or "Tracks" (title, artist or
album contain the letters; MiniDLNA: also parts of words). An artist opens the albums. The hits are a folder like any
other: play, play all, shuffle; hold goes back. Each word may be in the title, the artist or the album. On the web
page: the search field under "Music", with a button each for the server and Tidal, and tabs for artists, albums and tracks above the hits.
It starts with the artists; without one it shows the tracks. A new search replaces the last one. The browser loads
the small pictures itself, from the server or Tidal.

**Podcasts:** add a podcast's RSS feed on the web page ("Feed", e.g. from the podcast's page or a
directory like fyyd.de or podcastindex.org); up to 12, HTTP or HTTPS. Menu, Music, "Podcasts" (also
without a media server): the podcasts, in each the episodes newest first, with the show's picture and the
length. They play, seek and go on like tracks; the newest first, so "Play all" plays newer to older.
A feed with years of episodes is read up to 1.5 MB (its newest few hundred).

**What plays:** what the radio's decoder knows: MP3, AAC (also .m4a), FLAC, Ogg Vorbis, Opus, WAV. ALAC and
WMA do not; a track that will not play is skipped, after three in a row it stops.

`/music` (GET) gives the server, the folder shown and what plays; POST `op=` `search`, `addr&a=host:port`,
`server&i=`, `home`, `open&i=`, `up`, `page&d=-1|1`, `play&i=`, `all` (`&sh=1` shuffled), `next`, `prev`,
`pause`, `shuffle&on=0|1`, `find&q=words` (`&in=server|tidal`, else where the list shown is from; `&k=r|a|t` artists, albums or
tracks, else artists and, without any, tracks), `seek&d=±seconds`, `pods` (open the podcasts), `padd&u=feed URL`,
`pdel&i=`.

## Tidal (N16R8 only, experimental, not supported)

With a Tidal subscription the board plays straight from Tidal: your tracks, albums, playlists and artists, and a
search. **This is unofficial.** Tidal's [developer terms](https://developer.tidal.com/documentation/guidelines/guidelines-developer-terms)
keep full tracks to its own players and let Tidal close accounts, and it may stop working any day. It is off until
you set it up, at your own risk and without support; this project has no connection with Tidal.

1. Web page, "Tidal (experimental)", "Client ID": enter an ID and its secret, Save. None comes with the firmware
   or this repository; for the unofficial interface see [python-tidal](https://github.com/EbbLabs/python-tidal).
   An ID registered at Tidal's developer portal is reported to be refused when playing.
2. "Log in": open the link, log in on Tidal's own page and allow the device. Your password never comes to the board.
3. Menu, Music, "Tidal", or "Open" on the web page. "Search" there looks for artists, albums
   or tracks; an artist opens the top tracks, EPs and singles, and the albums.

| | |
|---|---|
| Sound | FLAC 16 bit / 44.1 kHz if Tidal gives it as one file, else AAC 320 kbit/s (all we got in our tests); the page shows what the last track came as |
| Seeking | goes on there after about 2 seconds |
| Not there | hi-res (it comes in pieces), copy-protected streams, downloads |
| Kept on the board | client ID, secret and Tidal's token, unencrypted in its flash; the web page never shows them. "Log out" removes the token, saving an empty ID everything |

The page itself is plain HTTP without a password, so enter the ID in your own network only. If Tidal asks for a pause
(HTTP 429, or its abuse check) the board sends nothing until the pause is over.

## AirPlay (N16R8 only)

iPhone, iPad and Mac play straight to the board: it shows up in the AirPlay list under its name (web page,
System, Name; else `phosphor-xxxx`). AirPlay 1 (RAOP), as an AirPort Express or shairport-sync in
its classic mode: ALAC (or PCM) at 44.1 kHz, AES-encrypted, no password. While a phone plays, the source is
"AirPlay"; when it stops, the source that played before comes back (the radio plays again if it played).
Choosing the radio or verpixeld on the board lets the phone go.

| | |
|---|---|
| Display | song, artist and album from the phone, its time and bar; "AirPlay" with the sign while nothing more is known |
| Knob | turn = volume (the phone's slider follows), click = play/pause, press + turn = next/previous (on the phone, by DACP) |
| Phone's volume slider | sets the board's volume (-30..0 dB to 0..100) |
| Delay | about 2 s, what the sender expects: video on the phone stays in step |

How it works: mDNS `_raop._tcp` as `<MAC>@<name>`; RTSP on port 5002 (OPTIONS with the Apple-Challenge
answered with the AirPort key, ANNOUNCE, SETUP, RECORD, FLUSH, SET/GET_PARAMETER, TEARDOWN; GET/POST, which
only AirPlay 2 uses, get 501); RTP on UDP 6000 (audio), 6001 (control: lost packets are asked for again),
6002 (timing). A jitter buffer of 512 packets (4 s) in PSRAM sorts by sequence number; playback starts at
1.5 s of buffer, the player's ring adds 0.4 s. The buffer level is measured 2 s after the start and held
there by dropping or repeating a single sample now and then (the phone's clock against the I2S clock). The
ALAC decoder is David Hammerton's `alac.c` (MIT licence, as in shairport-sync), changed to take its buffers
from internal RAM first and to report missing memory. Not there: AirPlay 2 (multi-room), password.

Pause and play from the knob (as the iPhone does it, 04.12.): a click pauses on the board at once (the
phone's own stop would come ~2 s later) and asks the phone to pause (DACP). The phone keeps sending silence
and ends the session (TEARDOWN) ~7 s later; the board then stays "parked" on AirPlay for 3 minutes with the
song shown, and a click asks the phone to play, which connects anew. Another source, standby or the 3
minutes let it go. Packets from before a FLUSH, and late ones asked for again, never restart an empty
buffer; a run of 8 or more missing packets (the phone went on further along) is skipped at once. The
phone's remote is looked up (mDNS SRV, then PTR) when it starts to play, in a task of its own, so the
sound never waits for it. `/airplaylog` lists the last 48 events (requests and answers, flushes, playout
starts, the buffer running dry, the remote).

Tested 03.12. with a sender of our own (RSA key exchange, AES, ALAC frames of 352 samples, metadata,
progress): the Apple-Response checks out with the public key; 3131 of 3132 packets came over Wi-Fi and
decoded bit-exactly (CRC-32 of every packet against ffmpeg's decoding; the one missing was lost on Wi-Fi).
The compressed ALAC path decoded 100 frames from ffmpeg's encoder bit-exactly too (about 18 % of one core in
real time). Tested 04.12. with an iPhone: plays, pause and play from the knob and from the phone, volume
both ways. `/status` has an `airplay` block (packets, asked again, lost, late, drift corrections, parked).

## Battery (N16R8 only, optional parts)

For a cell behind an HW-775 (IP5306). Three small circuits; without the first one nothing of this shows and nothing
switches off (the board finds out by itself).

| GPIO | Circuit | For |
|---|---|---|
| 8 | BAT+ – 47 kΩ – GPIO 8 – 27 kΩ – GND | the cell's voltage |
| 14 | VIN (charger's 5 V) – 100 kΩ – GPIO 14 – 150 kΩ – GND | charger plugged in or not |
| 21 | GPIO 21 – 10 kΩ – base of a BC547, emitter to GND, collector to the contact of the HW-775's button that is not GND | switching off |

Measure before connecting the GPIOs: about 1.2 to 1.55 V at the first middle, 3.0 V at the second.

- **Display:** a battery with its percentage stands on Now playing, and one in standby (moving while it charges);
  plugging in and out is announced. The percentage comes from the voltage alone, so it is a rough one. It only rises
  on the charger and only falls on the cell, slowly; what the charging current adds to the voltage is measured at each
  change and taken off. Near full the voltage stands still, there it counts up by time.
- **Calibrate:** measure the cell with a multimeter and enter the volts on the web page (Battery). Up to 10 % off the
  47k/27k values are taken; anything else is a wiring fault.
- **Low:** below 3.48 V the battery blinks and a message comes every 5 minutes. After a minute below 3.30 V the board
  switches the HW-775 off (not with the charger in; with a smoke alarm on only below 3.10 V).
- **Power off:** Setup, "Power off", or the web page (`POST /off`). Two short presses on the HW-775's button, by the
  transistor. Only that button switches it on again. Not tested on the device yet, nor is
  switching off when empty.
- **Charger pulled out:** the HW-775's 5 V dip while it changes over to the cell. The board holds the VFD, the biggest
  load, in reset for 0.6 s then and starts it anew. On the
  first build that is not enough: the ESP32 loses its supply too and starts anew by itself (it needs a buffer of its own).

`/status` has it all as `bat`: volts, millivolts at the pin, percent, charger, and how often it was pulled out.

## Web page and update

`http://<ip>:5000/`: status, volume, jitter cushion, VFD on/off, brightness and clock, encoder steps and
direction, weather place, the songs played (`/history`, JSON), Wi-Fi, battery, name, firmware upload, restart.
`/status` is what verpixeld reads.

```powershell
curl.exe -H "Expect:" --data-binary "@_build/phosphor/phosphor.ino.bin" http://<ip>:5000/update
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
off. The amp on GPIO 7 is switched off after 2 s of silence, and while "Speaker" is off.

**Views** (full screen, levels before the volume, 0 VU = -12 dBFS RMS): two VU instruments with the VU
scale, a heavy red zone, peak LED and a sprung needle that overshoots a hair; a deck-style LED meter with
peak hold and a scale stretched near 0 dB; 32 spectrum columns with falling peak caps and an automatic
range; a triggered scope with automatic gain; a goniometer with L/R levels and correlation; a big clock.
Idle: the clock, a starfield with a drifting clock, or the scenes in turn.

**Animations** (the scenes 7-14, small animated pictures in the manner of 2000s car-radio displays, own motifs drawn
from lines and sines, with the title and the clock in a strip on top): dolphins leaping out of rolling
waves (higher when it is loud), a flight over mountain ridges, a city at night, underwater with fish and
bubbles, a 3D spectrum landscape on a floating horizon, a race track. They are kept apart from the views:
the view stays as chosen, and after "animation after" minutes without the knob (while something plays) the
chosen animation takes over; "animations change" moves on to the next one every n minutes, each change
dissolving in. The first use of the knob brings the view back (a click does nothing else).

**Christmas and New Year** (scenes 13 and 14) can be chosen like any other animation; they stay then and do
not take turns with the rest. With "Holiday anim." on (the default) they also come by themselves, even with
the animation off:

- 24 December: snow on a cottage, a snowman and a tree whose lights follow the music; every half minute
  Santa's sleigh crosses the moon and writes a greeting.
- 31 December until 6:00 on 1 January: fireworks over the roofs (more when it is loud) with the time left to
  midnight, the last minute counted down in big figures, then the new year.

While something plays they come after "animation after" minutes without the knob, around midnight after 10
seconds. Without music they take the place of the idle picture for 3 of every 5 minutes. In standby the dim
clock stays. The time comes from the network (NTP); without it nothing comes by itself.

`GET /screen` returns the picture on the glass as a PBM (128x64), `/view?n=0..14` (GET or POST) sets
the view (7-14 set the animation), `/preview?n=<0..14>` shows one for 10 s while something plays
(`/preview?n=14&left=20`: New Year as if midnight were 20 s away), and `/ui?e=turn|click|double|hold|long|pressturn&d=<n>` works the knob, for screenshots and tests.
`/alarm` (GET) gives alarms, sleep timer and standby; POST `i=<0|1>&on=&min=&days=&station=&vol=`
(station: a favorite, -1 last station, -2 beep, -3 music),
`test=<i>`, `stop=1`, `sleep=1` (next step) or `sleep=<min>`, `standby=0|1`.

**Access point choice:** the board scans all channels and takes the strongest access point (the default
took the first one found from channel 1, a far one at -85 dBm). It does not roam by itself, and after the
reset button while verpixeld sends, the near access point still holds the old link and the board can end up
on a far one. So it scans all channels 20 s after each connection, when the sound has trouble (at most every
2 minutes) and after 15 s below -65 dBm (at most every 5 minutes), and moves to an access point of the same
network at least 8 dB stronger. Not at -45 dBm or better; a scan costs about 100 ms of sound.

**Loss log:** `/status` `lossLog` (and the web page, "trouble") lists each stretch of trouble with
verpixeld's sound: seconds since start, lost packets of the gaps, under- and overruns, late packets, the
longest time without a packet, the weakest signal and the internal heap's largest block (`blk`).

**Crashes:** the core dump of the last crash stays in flash; `GET /coredump` gives its task, PC and
backtrace (decode with `xtensa-esp32s3-elf-addr2line -pfiaC -e phosphor.ino.elf <addresses>` of that
build). During a firmware update the display stands still: the flash erases held up its frames past the
task watchdog, which restarted the board in the middle of the upload.

**Wi-Fi 802.11b/g only (default, web page "Wi-Fi 802.11b/g only"):** with UniFi U7 access points the ESP32
kept its link but received nothing for 2 to 5 s every few seconds; the access point then retried at
falling rates and the 2.4 GHz channel went to 99 % air time. Without 802.11n (no A-MPDU aggregation) the
same speaker lost no packet in minutes (01.12.). 54 Mbit/s is plenty for 1.5 Mbit/s of sound. The web page
also shows the access point, channel, Wi-Fi drops with their reason, and free memory.

## Build

```powershell
# ESP32-S3-N16R8
arduino-cli compile --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB" --output-dir _build/phosphor_n16r8 phosphor
# ESP32-S3-Zero
arduino-cli compile --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=4M" --output-dir _build/phosphor phosphor
arduino-cli upload -p COM3 --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=4M" --input-dir _build/phosphor phosphor
```

Needs the U8g2 library; the N16R8 also ESP32-audioI2S 3.0.13 and ArduinoJson 7. USB upload works without
pressing BOOT on the N16R8 (USB port marked USB). Opening the serial port resets the S3 (USB CDC), that is normal.
