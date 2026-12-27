// Noritake GU128X64-800B on the serial interface (jumper J2 shorted), through a 3.3 -> 5 V level shifter.
// Software clock: the S3's SPI block did not work with the display (likely lets SCK drop between bytes).
// Every byte has its own /CSS cycle; C/D is read at the 8th rising edge; MSB first; SCK idles high.
// After every reset: clear, wait, all display areas to graphic RAM (no font ROM in this version).
//
// Screens: playing (title marquee, artist/station, time bar, spectrum, volume, clock), volume overlay,
// idle clock (dimmed, drawn a few pixels elsewhere every few minutes), Wi-Fi set-up and status lines.
// Burn-in: this glass shows worn dots where a till printed SUBTOTAL/TOTAL (bottom area); the spectrum sits
// there, because it changes all the time.
#pragma once

static uint32_t hash32(uint32_t x);                          // Scenes.h
static void drawScene(U8G2 &g, int scene, uint32_t now);

struct Vfd {
  U8G2 g;
  uint8_t sent[8][128];        // what the glass shows, to send only changed pages
  bool sentValid = false;
  uint32_t halfCycles = 240, gapCycles = 96;
  uint32_t lastFlushUs = 0;
  uint8_t shownBright = 0xFF;
  bool ready = false;

  static constexpr uint32_t M_SCK = 1u << PIN_VFD_SCK, M_DATA = 1u << PIN_VFD_DATA;
  static constexpr uint32_t M_CSS = 1u << PIN_VFD_CSS, M_CD = 1u << PIN_VFD_CD;
  static inline void hi(uint32_t m) { REG_WRITE(GPIO_OUT_W1TS_REG, m); }
  static inline void lo(uint32_t m) { REG_WRITE(GPIO_OUT_W1TC_REG, m); }
  static inline void waitUntil(uint32_t t) { while ((int32_t)(ESP.getCycleCount() - t) < 0) {} }

  void updateTiming() {
    uint32_t cpu = getCpuFrequencyMhz() * 1000000u;
    uint32_t hz = constrain(cfg.vfdKhz, 100u, 5000u) * 1000u;
    halfCycles = max<uint32_t>(30, cpu / (2 * hz));
    gapCycles = cpu / 2500000;   // 400 ns
  }

  void sendByte(uint8_t b, bool cmd) {
    if (cmd) hi(M_CD); else lo(M_CD);
    lo(M_CSS);
    waitUntil(ESP.getCycleCount() + gapCycles);
    uint32_t t = ESP.getCycleCount();
    for (int i = 7; i >= 0; i--) {
      lo(M_SCK);
      if ((b >> i) & 1) hi(M_DATA); else lo(M_DATA);
      t += halfCycles; waitUntil(t);
      hi(M_SCK);
      t += halfCycles; waitUntil(t);
    }
    waitUntil(ESP.getCycleCount() + gapCycles);
    hi(M_CSS);
    waitUntil(ESP.getCycleCount() + gapCycles);
  }
  void cmd(uint8_t b) { sendByte(b, true); }
  void data(uint8_t b) { sendByte(b, false); }

  void setupAreas(uint8_t bright) {
    for (uint8_t n = 0; n < 8; n++) { cmd(0x62); cmd(n); data(0xFF); }
    cmd(0x84);                 // X increments after each data byte
    cmd(0x24); cmd(0x40);      // layer 0, graphic display on
    cmd(0x40 | (bright & 0x0F));
    shownBright = bright;
  }

  void begin() {
    u8g2_Setup_ssd1306_128x64_noname_f(g.getU8g2(), U8G2_R0, u8x8_byte_empty, u8x8_dummy_cb);
    pinMode(PIN_VFD_SCK, OUTPUT);
    pinMode(PIN_VFD_DATA, OUTPUT);
    pinMode(PIN_VFD_CSS, OUTPUT);
    pinMode(PIN_VFD_CD, OUTPUT);
    pinMode(PIN_VFD_RES, OUTPUT);
    hi(M_CSS | M_SCK);
    updateTiming();
    restartGlass();
    ready = true;
  }

  /** Reset and set-up of the display itself: at the start, and after its 5 V dipped (Power.h). */
  void restartGlass() {
    // The datasheet gives no ready time after a reset; 250 ms works, 50 ms did not. Twice, to be sure.
    for (int pass = 0; pass < 2; pass++) {
      digitalWrite(PIN_VFD_RES, LOW);
      delay(10);
      digitalWrite(PIN_VFD_RES, HIGH);
      delay(250);
      cmd(0x5F);
      delay(2);
      setupAreas(cfg.vfdBright);
    }
    sentValid = false;
  }

  /** Sends the pages that changed (all of them when forced). */
  void flush(bool all) {
    uint32_t t0 = micros();
    int pages = 0;
    const uint8_t *buf = g.getBufferPtr();
    for (uint8_t page = 0; page < 8; page++) {
      const uint8_t *row = buf + page * 128;
      if (!all && sentValid && memcmp(row, sent[page], 128) == 0) continue;
      pages++;
      cmd(0x64); cmd(0);
      cmd(0x60); cmd(page);
      for (int x = 0; x < 128; x++) data(row[x]);
      memcpy(sent[page], row, 128);
    }
    sentValid = true;
    if (pages) lastFlushUs = micros() - t0;   // the time of the last real transfer, for the status line
  }

  /** Phosphor's logo: a glowing dot sending waves (radio, the tube's phosphor), the name, what it plays.
   *  t = ms since it came up: the waves go out one by one (all of them from 1.2 s). */
  void drawLogo(uint32_t t) {
    const int cx = 16, cy = 25;
    g.drawDisc(cx, cy, 3);
    static const uint8_t R[3] = {7, 11, 15};
    for (int i = 0; i < 3; i++) {
      if (t < 450u + 250u * i) break;
      g.drawCircle(cx, cy, R[i], U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_LOWER_RIGHT);
      g.drawCircle(cx, cy, R[i], U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_LOWER_LEFT);
      // Open at top and bottom, as waves are: a few dots taken out of each ring.
      g.setDrawColor(0);
      g.drawBox(cx - R[i] / 2, cy - R[i] - 1, R[i] + 1, 3);
      g.drawBox(cx - R[i] / 2, cy + R[i] - 1, R[i] + 1, 3);
      g.setDrawColor(1);
    }
    g.setFont(u8g2_font_logisoso16_tr);
    const char *name = "PHOSPHOR";
    int nw = g.getStrWidth(name);
    int nx = 34 + (94 - nw) / 2;
    g.drawStr(nx, 33, name);
    g.drawHLine(nx, 37, nw);                    // a fine line under the name, as on a hi-fi front
    g.setFont(u8g2_font_4x6_tf);
    // What it plays, the words apart by a dot with 2 px on each side ("radio · dlna · ..." with spaces
    // would be 136 px of 4x6, wider than the glass).
    static const char *const Words[] = {"radio", "dlna", "airplay", "verpixeld"};
    int w = 3 * 5;
    for (const char *word : Words) w += g.getStrWidth(word);
    int x = (128 - w) / 2;
    for (int i = 0; i < 4; i++) {
      if (i) { g.drawPixel(x + 2, 47); x += 5; }
      g.drawStr(x, 50, Words[i]);
      x += g.getStrWidth(Words[i]);
    }
    g.drawStr((128 - g.getStrWidth(FW_VERSION)) / 2, 61, FW_VERSION);
  }

  /** Shows the start screen again (web: /splash), for a look at it. */
  void replaySplash() { splashUntil = millis() + 2500; }

  void splash(const char *a, const char *b) {
    if (!cfg.vfd || !ready) return;
    g.clearBuffer();
    g.setFont(u8g2_font_helvB12_tf);
    g.drawUTF8((128 - g.getUTF8Width(a)) / 2, 30, a);
    g.setFont(u8g2_font_6x10_tf);
    g.drawUTF8((128 - g.getUTF8Width(b)) / 2, 46, b);
    flush(true);
  }

  // ---- screens ----

  /**
   * verpixeld's title: "Artist - Title", radio "Artist - Title \xC2\xB7 Station" or just the station.
   * Gives the song title and the second line (artist, station).
   */
  static void splitTitle(const char *in, char *title, size_t tn, char *sub, size_t sn) {
    static const char Dot[] = " \xC2\xB7 ";   // " · " in UTF-8
    char t[200];
    snprintf(t, sizeof t, "%s", in);
    char station[100] = "";
    char *dot = nullptr;
    for (char *p = strstr(t, Dot); p; p = strstr(p + 1, Dot)) dot = p;
    if (dot && dot != t) { snprintf(station, sizeof station, "%s", dot + strlen(Dot)); *dot = 0; }
    char artist[100] = "";
    char *dash = strstr(t, " - ");
    if (dash && dash != t) {
      *dash = 0;
      snprintf(artist, sizeof artist, "%s", t);
      snprintf(title, tn, "%s", dash + 3);
    } else {
      snprintf(title, tn, "%s", t);
    }
    if (artist[0] && station[0]) snprintf(sub, sn, "%s \xC2\xB7 %s", artist, station);
    else snprintf(sub, sn, "%s", artist[0] ? artist : station);
  }

  /** A small speaker: a box and a cone, 7 px high, at the text baseline y. */
  void speakerIcon(int x, int y) {
    g.drawBox(x, y - 5, 2, 3);
    g.drawLine(x + 2, y - 5, x + 4, y - 7);
    g.drawLine(x + 2, y - 3, x + 4, y - 1);
    g.drawVLine(x + 4, y - 7, 7);
  }

  /** A line that scrolls round when it is wider than the room from x0 to the right edge. */
  void marquee(const char *text, int y, uint32_t now, uint32_t &since, char *last, size_t lastN, int x0 = 0) {
    if (strcmp(text, last) != 0) { snprintf(last, lastN, "%s", text); since = now; }
    int w = g.getUTF8Width(text), room = 128 - x0;
    if (w <= room) { g.drawUTF8(x0, y, text); return; }
    // Wait 1.5 s at the start, then scroll at 35 px/s round and round.
    int span = w + 32;
    uint32_t t = now - since;
    int off = t < 1500 ? 0 : (int)(((t - 1500) * 35 / 1000) % span);
    if (x0) g.setClipWindow(x0, 0, 128, 64);
    g.drawUTF8(x0 - off, y, text);
    if (w - off < room) g.drawUTF8(x0 + span - off, y, text);
    if (x0) g.setMaxClipWindow();
  }

  static void clockText(char *out, size_t n, bool seconds) {
    int s = secondsOfDay();
    if (s < 0) { snprintf(out, n, seconds ? "--:--:--" : "--:--"); return; }
    if (seconds) snprintf(out, n, "%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(out, n, "%02d:%02d", s / 3600, (s / 60) % 60);
  }

  /** What plays: verpixeld's title, or the radio's "Artist - Title \xC2\xB7 Station". */
  static void currentTitle(char *t, size_t n) {
    if (radio.source == SRC_RADIO) { radio.titleLine(t, n); return; }
    if (radio.source == SRC_AIRPLAY) { airplay.titleLine(t, n); return; }
    portENTER_CRITICAL(&hostMux);
    snprintf(t, n, "%s", host.title);
    portEXIT_CRITICAL(&hostMux);
  }

  /**
   * A small radio mast (17 x 10 px, top left at x, y; below the artist line): a thin antenna on a lattice
   * tower, and on both sides of its tip two arcs that ripple outwards slowly: inner, both, outer, quiet;
   * 0.9 s a step.
   */
  void radioMast(int x, int y, uint32_t now) {
    static const uint8_t Mast[][2] = {{8, 1}, {8, 2}, {7, 3}, {8, 3}, {9, 3}, {8, 4}, {7, 5}, {9, 5}, {6, 6},
                                      {7, 6}, {8, 6}, {9, 6}, {10, 6}, {6, 7}, {8, 7}, {10, 7}, {6, 8}, {7, 8},
                                      {8, 8}, {9, 8}, {10, 8}, {5, 9}, {11, 9}};
    static const uint8_t Inner[][2] = {{11, 0}, {12, 1}, {12, 2}, {12, 3}, {11, 4}};
    static const uint8_t Outer[][2] = {{14, 0}, {15, 1}, {15, 2}, {15, 3}, {14, 4}};
    for (auto &p : Mast) g.drawPixel(x + p[0], y + p[1]);
    int step = (now / 900) % 4;   // 0 quiet, 1 inner, 2 both, 3 outer
    auto arcs = [&](const uint8_t (*a)[2], int n) {
      for (int i = 0; i < n; i++) {
        g.drawPixel(x + a[i][0], y + a[i][1]);
        g.drawPixel(x + 16 - a[i][0], y + a[i][1]);
      }
    };
    if (step == 1 || step == 2) arcs(Inner, 5);
    if (step == 2 || step == 3) arcs(Outer, 5);
  }

  /** The AirPlay sign: a screen with a triangle under it (11 x 8 px, top left at x, y). */
  void airplayIcon(int x, int y) {
    g.drawFrame(x, y, 11, 6);
    g.setDrawColor(0);
    g.drawBox(x + 3, y + 4, 5, 2);
    g.setDrawColor(1);
    g.drawTriangle(x + 5, y + 3, x + 1, y + 8, x + 10, y + 8);
  }

  /** The cell's level, 13 x 6 px, top left at x, y: blinks when low, fills up in steps with the charger in. */
  void batteryIcon(int x, int y, uint32_t now) {
    if (power.low() && (now / 500) % 2) return;
    g.drawFrame(x, y, 12, 6);
    g.drawVLine(x + 12, y + 2, 2);
    int w = (power.pct * 8 + 50) / 100;
    if (power.plugged) w += (now / 400) % (9 - min(w, 8));
    if (w > 0) g.drawBox(x + 2, y + 2, w, 2);
  }

  void drawPlaying(uint32_t now) {
    static uint32_t titleSince = 0, artistSince = 0;
    static char lastTitle[100], lastArtist[100];
    char t[200], title[100], artist[100];
    currentTitle(t, sizeof t);
    splitTitle(t, title, sizeof title, artist, sizeof artist);
    bool isRadio = radio.source == SRC_RADIO, isAir = radio.source == SRC_AIRPLAY;
    if (!title[0]) snprintf(title, sizeof title, "%s", isRadio ? "Radio" : isAir ? "AirPlay" : audio.live ? "verpixeld" : "");
    if (!artist[0] && !isRadio && !isAir && (host.setFlags & 8)) snprintf(artist, sizeof artist, "Radio");

    // The cover (AirPlay) or the station's logo (radio), 32 x 32 at the top left; the text moves right of it.
    static uint8_t pic[PicBytes];
    // A logo stands still for as long as the station plays: shown only 30 s after tuning in and 20 s after
    // each new song (then the mast again), so it cannot burn into the glass. A cover changes with the song.
    bool logoTime = now - radio.tunedAt < 30000 || now - titleSince < 20000;
    bool isTrack = isRadio && radio.music;   // a track from the music library: its album art, time and bar
    bool hasPic = isAir || isTrack ? pictures.getCover(pic)
                : isRadio && cfg.logos ? (pictures.getLogo(radio.url, radio.station, pic) && logoTime) : false;
    int x0 = hasPic ? PicSize + 3 : 0;
    if (hasPic) g.drawBitmap(0, 0, PicSize / 8, PicSize, pic);

    g.setFont(u8g2_font_7x13B_tf);
    marquee(title, 11, now, titleSince, lastTitle, sizeof lastTitle, x0);
    g.setFont(u8g2_font_5x8_tf);
    marquee(artist, 21, now, artistSince, lastArtist, sizeof lastArtist, x0);

    // Time and bar (files with a length); radio and streams show only the time that runs. Sound that no
    // player owns (a camera in the VLC extension, an extension's own sound) has no time: a blinking LIVE.
    char a[12], b[12];
    if (isRadio && !isTrack) {
      // The radio: its state on the left (an antenna with waves while it plays), codec and bit rate right.
      char st[24] = "", cb[20] = "";
      bool failed = radio.error[0] && !radio.connecting;
      if (!radio.playing) snprintf(st, sizeof st, "stopped");
      else if (!audio.live) snprintf(st, sizeof st, "%s", failed ? "no signal" : "tuning...");
      else snprintf(st, sizeof st, "RADIO");
      if (audio.live && !hasPic) {
        radioMast(0, 23, now);
        g.drawStr(20, 32, st);
      } else if (audio.live) {
        g.drawStr(x0, 32, st);   // the logo stands for the mast
      } else {
        // "tuning" with dots that come one by one.
        if (radio.playing && !failed) st[6 + (now / 400) % 4] = 0;
        g.drawStr(x0, 32, st);
      }
      if (radio.codec[0] && audio.live) {
        if (radio.bitrate) snprintf(cb, sizeof cb, "%s %luk", radio.codec, (unsigned long)radio.bitrate);
        else snprintf(cb, sizeof cb, "%s", radio.codec);
        g.drawStr(128 - g.getStrWidth(cb), 32, cb);
      }
      return drawPlayingRest(now);
    }
    uint32_t pos = positionMs() / 1000, dur = host.durMs / 1000;
    if (isTrack) {
      // Paused and turned: where it will go on; seeking: where it goes.
      pos = radio.paused && g_seekPreview >= 0 ? (uint32_t)g_seekPreview : radio.position();
      dur = radio.durS;
      const char *st = !radio.playing ? "stopped"
                       : radio.paused ? (g_seekPreview >= 0 ? nullptr : "paused")
                       : radio.skipTo >= 0 ? nullptr
                       : !audio.live ? "loading..." : nullptr;
      if (st) {
        g.drawStr(x0, 32, st);
        return drawPlayingRest(now);
      }
    } else if (isAir) {
      // AirPlay: the song's time and bar if the phone sends its progress, else the AirPlay sign.
      pos = airplay.positionMs() / 1000;
      dur = airplay.lengthMs() / 1000;
      if (!dur || airplay.paused || !airplay.streaming) {
        const char *s = airplay.paused ? "paused" : airplay.streaming ? "AIRPLAY" : "waiting...";
        if (hasPic) g.drawStr(x0, 32, s);
        else { airplayIcon(0, 24); g.drawStr(13, 32, s); }
        return drawPlayingRest(now);
      }
    } else if (host.state != Playing && host.state != Paused && audio.live) {
      if ((now / 600) % 2) g.drawDisc(3, 28, 2);
      g.drawStr(9, 32, "LIVE");
      return drawPlayingRest(now);
    }
    snprintf(a, sizeof a, "%lu:%02lu", (unsigned long)(pos / 60), (unsigned long)(pos % 60));
    g.drawStr(x0, 32, a);
    if (dur > 0) {
      snprintf(b, sizeof b, "%lu:%02lu", (unsigned long)(dur / 60), (unsigned long)(dur % 60));
      int bw = g.getStrWidth(b);
      g.drawStr(128 - bw, 32, b);
      int bx0 = x0 + g.getStrWidth(a) + 4, bx1 = 128 - bw - 4;
      g.drawFrame(bx0, 26, bx1 - bx0, 6);
      g.drawBox(bx0, 26, (bx1 - bx0) * min<uint32_t>(pos, dur) / dur, 6);
    } else if (host.state == Paused) {
      g.drawStr(40, 32, "paused");
    }
    drawPlayingRest(now);
  }

  /** Spectrum, volume and clock: the lower part of "now playing". */
  void drawPlayingRest(uint32_t now) {

    // Spectrum (16 bands x 6 px) over the worn area at the bottom (computed once per frame in frame()).
    // Automatic range as in the big spectrum: the loudest band sets the top and comes down slowly, so the
    // bars move instead of standing at three quarters.
    static float top = 0.5f;
    float mx = 0;
    for (int i = 0; i < Bands; i++) mx = max(mx, audio.bands[i]);
    top = max(max(mx, top - 0.0015f), 0.25f);
    for (int i = 0; i < Bands; i++) {
      float v = audio.live ? constrain((audio.bands[i] - (top - 0.4f)) / 0.42f, 0.0f, 1.0f) : 0;
      int h = (int)(v * 24);
      if (h > 0) g.drawBox(i * 6, 64 - h, 5, h);
    }

    // Volume and clock on the right.
    char v[12], c[8];
    if (power.shows()) {
      batteryIcon(100, 35, now);
      snprintf(v, sizeof v, "%d", (int)power.pct);
      g.setFont(u8g2_font_4x6_tf);
      g.drawStr(115, 41, v);
      g.setFont(u8g2_font_5x8_tf);
    }
    speakerIcon(100, 50);
    if (effectiveMute()) snprintf(v, sizeof v, "off");
    else snprintf(v, sizeof v, "%u", effectiveVolume());
    g.drawStr(107, 50, v);
    clockText(c, sizeof c, false);
    g.drawStr(100, 62, c);
  }

  /** Title and artist in one small line on top, for the VU and clock views. */
  void titleLine(uint32_t now, int y) {
    static uint32_t since = 0;
    static char last[200];
    char t[200], title[100], sub[100], line[200];
    currentTitle(t, sizeof t);
    splitTitle(t, title, sizeof title, sub, sizeof sub);
    if (sub[0]) snprintf(line, sizeof line, "%s \xC2\xB7 %s", title, sub);
    else snprintf(line, sizeof line, "%s", title);
    g.setFont(u8g2_font_5x8_tf);
    marquee(line, y, now, since, last, sizeof last);
  }

  void drawBigClock(uint32_t now) {
    char c[12];
    clockText(c, sizeof c, false);
    g.setFont(u8g2_font_logisoso28_tn);
    g.drawStr((128 - g.getStrWidth(c)) / 2, 34, c);
    titleLine(now, 50);
    // A thin level bar under it, in dB (-40 .. 0 dBFS): it breathes with the music instead of standing full.
    float db = 20 * log10f(max(audio.blockL, audio.blockR) + 1e-6f);
    float target = audio.live ? constrain((db + 40) / 40, 0.0f, 1.0f) : 0;
    levelBar = target > levelBar ? target : levelBar - 0.03f;
    int w = (int)(max(0.0f, levelBar) * 128);
    if (w > 1) g.drawBox((128 - w) / 2, 58, w, 3);
  }
  float levelBar = 0;

  void drawVolume() {
    char v[8];
    g.setFont(u8g2_font_6x10_tf);
    g.drawStr(0, 12, "Volume");
    if (effectiveMute()) {
      g.setFont(u8g2_font_helvB18_tf);
      g.drawStr(20, 44, "MUTE");
    } else {
      snprintf(v, sizeof v, "%u", effectiveVolume());
      g.setFont(u8g2_font_logisoso28_tn);
      g.drawStr((128 - g.getStrWidth(v)) / 2, 44, v);
    }
    g.drawFrame(0, 52, 128, 10);
    g.drawBox(2, 54, 124 * effectiveVolume() / 100, 6);
  }

  /** A 9 x 7 weather sign, top left at x, y: 0 sun .. 6 thunder (Weather::kind). */
  void weatherIcon(int x, int y, int k) {
    auto cloud = [&](int cx, int cy) {   // 9 x 4
      g.drawHLine(cx + 2, cy, 4);
      g.drawHLine(cx + 1, cy + 1, 7);
      g.drawHLine(cx, cy + 2, 9);
      g.drawHLine(cx, cy + 3, 9);
    };
    switch (k) {
      case 0:   // sun: a disc with rays
        g.drawDisc(x + 4, y + 3, 2);
        g.drawPixel(x + 4, y); g.drawPixel(x + 4, y + 6); g.drawPixel(x + 1, y + 3); g.drawPixel(x + 7, y + 3);
        g.drawPixel(x + 2, y + 1); g.drawPixel(x + 6, y + 1); g.drawPixel(x + 2, y + 5); g.drawPixel(x + 6, y + 5);
        break;
      case 1: g.drawDisc(x + 6, y + 2, 2); cloud(x, y + 3); break;
      case 2: cloud(x, y + 2); break;
      case 3: for (int r = 0; r < 3; r++) g.drawHLine(x + (r & 1), y + 1 + r * 2, 8); break;
      case 4: cloud(x, y); for (int i = 0; i < 3; i++) g.drawPixel(x + 1 + i * 3, y + 5 + (i & 1)); break;
      case 5: cloud(x, y); for (int i = 0; i < 3; i++) { g.drawPixel(x + 1 + i * 3, y + 5); g.drawPixel(x + 1 + i * 3, y + 6); } break;
      default: cloud(x, y); g.drawLine(x + 5, y + 4, x + 3, y + 6); g.drawPixel(x + 4, y + 5); break;
    }
  }
  /** "12°" (the temperature, rounded), "" without weather. */
  static void weatherText(char *out, size_t n) {
    if (!weather.valid) { out[0] = 0; return; }
    snprintf(out, n, "%d\xC2\xB0", (int)lroundf(weather.temp));
  }
  /** Sign and temperature with the baseline at y, starting at x; returns the width (0 without weather). */
  int weatherBadge(int x, int y) {
    char t[12];
    weatherText(t, sizeof t);
    if (!t[0]) return 0;
    g.setFont(u8g2_font_5x8_tf);
    weatherIcon(x, y - 7, weather.kind());
    g.drawUTF8(x + 11, y, t);
    return 11 + g.getUTF8Width(t);
  }
  int weatherWidth() {
    char t[12];
    weatherText(t, sizeof t);
    if (!t[0]) return 0;
    g.setFont(u8g2_font_5x8_tf);
    return 11 + g.getUTF8Width(t);
  }

  void drawIdle(uint32_t now) {
    char c[12];
    clockText(c, sizeof c, false);
    g.setFont(u8g2_font_logisoso28_tn);
    int w = g.getStrWidth(c);
    int dx = (int)((now / 180000) % 5) * 2 - 4;   // -4..+4 px every 3 minutes, centred text never clipped
    g.drawStr((128 - w) / 2 + dx, 38, c);
    g.setFont(u8g2_font_5x8_tf);
    // Without verpixeld: the address to enter there (Settings -> Audio -> Panels).
    char line[40];
    if (radio.source == SRC_RADIO) snprintf(line, sizeof line, "Radio %s", radio.playing ? radio.station : "off");
    else if (radio.source == SRC_AIRPLAY) snprintf(line, sizeof line, "AirPlay %s", airplay.client);
    else if (millis() - host.lastSeen < 5000) snprintf(line, sizeof line, "verpixeld");
    else snprintf(line, sizeof line, "%s", WiFi.localIP().toString().c_str());
    g.drawStr(max(0, (128 - g.getStrWidth(line)) / 2 + dx), 54, line);
    int ww = weatherWidth();
    if (ww) weatherBadge(max(0, (128 - ww) / 2 + dx), 63);
  }

  void drawLines(const char *a, const char *b, const char *c) {
    g.setFont(u8g2_font_7x13B_tf);
    g.drawUTF8(0, 14, a);
    // 5 px wide: "phosphor-f798" (13 characters) needs 65 of the 128 dots.
    g.setFont(u8g2_font_5x8_tf);
    g.drawUTF8(0, 34, b);
    g.drawUTF8(0, 50, c);
  }

  /** A small bell (9 x 8 px, top left at x, y), swung by -1, 0 or 1 px at the bottom. */
  void bell(int x, int y, int swing) {
    g.drawPixel(x + 4, y);
    g.drawLine(x + 2, y + 1, x + 6, y + 1);
    g.drawBox(x + 1 + (swing > 0), y + 2, 7 - (swing != 0), 3);
    g.drawLine(x + swing, y + 5, x + 8 + swing, y + 5);
    g.drawPixel(x + 4 + swing * 2, y + 7);
  }

  /** "Thu 3 Dec", or "" while the date is not known. */
  static void dateText(char *out, size_t n) {
    static const char *const Wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const Mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    struct tm t;
    if (!localTm(t)) { out[0] = 0; return; }
    snprintf(out, n, "%s %d %s", Wd[t.tm_wday], t.tm_mday, Mo[t.tm_mon]);
  }

  /**
   * Standby: a big clock, the date and the next alarm, dim. The whole group wanders slowly over the glass
   * (a new place every 2 minutes, always fully inside), so no dot burns while the board sleeps for days.
   */
  void drawStandby(uint32_t now) {
    char c[12], d[24], a[12];
    clockText(c, sizeof c, false);
    dateText(d, sizeof d);
    alarmClock.nextText(a, sizeof a);
    g.setFont(u8g2_font_logisoso28_tn);
    int w = g.getStrWidth(c);
    uint32_t h = hash32(now / 120000);
    int x = (int)(h % (uint32_t)(128 - w + 1));
    int y = 31 + (int)((h >> 8) % 12);           // baseline 31..42: the date and alarm still fit below
    g.drawStr(x, y, c);
    // Under it: "Thu 3 Dec", and a bell with the next alarm if one is on.
    g.setFont(u8g2_font_5x8_tf);
    int dw = g.getStrWidth(d);
    int lw = dw + (a[0] ? (d[0] ? 8 : 0) + 11 + g.getStrWidth(a) : 0);
    int ww = weatherWidth();
    if (ww) lw += (lw ? 8 : 0) + ww;
    bool bat = power.shows() && lw + 19 <= 128;   // the cell, if there is room
    if (bat) lw += 19;
    int lx = constrain(x + (w - lw) / 2, 0, max(0, 128 - lw));
    g.setFont(u8g2_font_5x8_tf);
    g.drawStr(lx, y + 14, d);
    int ex = lx + dw;
    if (a[0]) {
      int bx = ex + (d[0] ? 8 : 0);
      bell(bx, y + 7, 0);
      g.drawStr(bx + 11, y + 14, a);
      ex = bx + 11 + g.getStrWidth(a);
    }
    if (ww) weatherBadge(ex + (ex > lx ? 8 : 0), y + 14);
    if (bat) batteryIcon(lx + lw - 13, y + 8, now);
  }

  /** The alarm rings: a big swinging bell, the time, and what the knob does. */
  void drawRinging(uint32_t now) {
    char c[12], t[24];
    clockText(c, sizeof c, false);
    int swing = ((now / 250) % 4 == 1) ? 1 : ((now / 250) % 4 == 3) ? -1 : 0;
    // Big bell (2x the small one, drawn by scaling the shape).
    int bx = 6 + swing * 2, by = 6;
    g.drawDisc(bx + 12, by + 2, 2);
    g.drawRBox(bx + 4, by + 4, 17, 14, 6);
    g.drawBox(bx + 1, by + 16, 23, 3);
    g.drawDisc(bx + 12 + swing * 3, by + 22, 2);
    g.setFont(u8g2_font_logisoso28_tn);
    g.drawStr(128 - g.getStrWidth(c), 34, c);
    g.setFont(u8g2_font_5x8_tf);
    snprintf(t, sizeof t, "Alarm %d", alarmClock.ringingIdx + 1);
    g.drawStr(0, 44, t);
    g.drawStr(0, 54, "click: snooze 9 min");
    g.drawStr(0, 63, "hold: off   turn: volume");
  }

  /** Breaks text into lines no wider than w (at blanks; a longer word is cut). Returns how many it needs. */
  int wrap(const char *text, int w, char lines[][48], int maxLines, bool &cut) {
    int n = 0;
    cut = false;
    while (*text) {
      while (*text == ' ') text++;
      if (!*text) break;
      char t[48];
      size_t fit = 0, blank = 0, i = 0;
      while (text[i] && i < sizeof t - 5) {
        size_t next = i + 1;
        while ((text[next] & 0xC0) == 0x80) next++;   // whole UTF-8 characters
        memcpy(t, text, next);
        t[next] = 0;
        if (g.getUTF8Width(t) > w) break;
        if (text[i] == ' ') blank = i;
        fit = i = next;
      }
      if (!fit) break;
      size_t take = !text[fit] || text[fit] == ' ' || !blank ? fit : blank;
      if (n < maxLines) { memcpy(lines[n], text, take); lines[n][take] = 0; }
      n++;
      if (text[take] && text[take] != ' ') cut = true;   // rather a smaller font, if there is one
      text += take;
    }
    return n;
  }

  /** Smoke: what and where, as big as it fits, the whole glass inverting every 0.6 s. */
  void drawSmoke(uint32_t now) {
    char t[sizeof smoke.text], head[32];
    portENTER_CRITICAL(&hostMux);
    memcpy(t, smoke.text, sizeof t);
    portEXIT_CRITICAL(&hostMux);
    // "Smoke · Kitchen, Hall": the kind goes into the head line, the rooms get the space.
    const char *where = t;
    char *dot = strstr(t, " \xC2\xB7 ");
    if (dot) { *dot = 0; where = dot + 4; }
    snprintf(head, sizeof head, "%s ALARM", !dot || !strcmp(t, "Smoke") ? "SMOKE" : !strcmp(t, "Carbon monoxide") ? "CO" : t);
    for (char *c = head; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    g.drawBox(0, 0, 128, 14);
    g.setDrawColor(0);
    g.setFont(u8g2_font_7x13B_tf);
    g.drawUTF8(max(0, (128 - g.getUTF8Width(head)) / 2), 12, head);
    g.setDrawColor(1);

    static const struct { const uint8_t *font; uint8_t lines, step, up; } Fonts[] = {
      {u8g2_font_helvB18_tf, 1, 22, 18}, {u8g2_font_helvB14_tf, 2, 19, 14}, {u8g2_font_helvB12_tf, 2, 18, 12},
      {u8g2_font_7x13B_tf, 3, 13, 10}, {u8g2_font_5x8_tf, 4, 9, 7}};
    static char lines[8][48];
    int n = 0, f = 0;
    for (; f < 5; f++) {
      g.setFont(Fonts[f].font);
      bool cut;
      n = wrap(where, 126, lines, 8, cut);
      if (n <= Fonts[f].lines && !cut) break;
    }
    int first = 0;
    if (f == 5) {             // more rooms than fit: two pages, 2.4 s each
      f = 4;
      n = min(n, 8);
      if (n > 4 && (now / 2400) % 2) first = 4, n -= 4;
      else n = min(n, 4);
    }
    int h = (n - 1) * Fonts[f].step + Fonts[f].up;
    int y = 15 + (40 - h) / 2 + Fonts[f].up;
    for (int i = 0; i < n; i++)
      g.drawUTF8(max(0, (128 - g.getUTF8Width(lines[first + i])) / 2), y + i * Fonts[f].step, lines[first + i]);

    const char *hint = smoke.silenced ? "hold: back to normal" : "click: silence";
    g.setFont(u8g2_font_5x8_tf);
    g.drawStr((128 - g.getStrWidth(hint)) / 2, 63, hint);
    if ((now / 600) % 2) {
      g.setDrawColor(2);      // XOR
      g.drawBox(0, 0, 128, 64);
      g.setDrawColor(1);
    }
  }

  /**
   * A new station: a dial as on an old tuner for 1.8 s, its needle gliding to the station's place (a place
   * made from the name, the same every time), the name above it.
   */
  void drawTuning(uint32_t now) {
    static float needle = 64;
    static char lastName[48];
    static float from = 64;
    static uint32_t since = 0;
    uint32_t h = 2166136261u;   // FNV-1a of the name
    for (const char *p = radio.station; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    float target = 8 + (float)(h % 113);
    if (strcmp(lastName, radio.station) != 0) {
      snprintf(lastName, sizeof lastName, "%s", radio.station);
      from = needle;
      since = now;
    }
    float k = min(1.0f, (now - since) / 1100.0f);
    k = 1 - (1 - k) * (1 - k) * (1 - k);         // eases out
    needle = from + (target - from) * k;

    g.setFont(u8g2_font_7x13B_tf);
    int w = g.getUTF8Width(radio.station);
    g.drawUTF8(w <= 128 ? (128 - w) / 2 : 0, 13, radio.station);
    // Scale: 87.5 .. 108 as on an FM dial, a tick every 4 px, a long one with a number every 20.
    g.setFont(u8g2_font_4x6_tf);
    for (int x = 4, i = 0; x <= 124; x += 4, i++) {
      bool big = i % 5 == 0;
      g.drawVLine(x, big ? 40 : 43, big ? 7 : 4);
      if (big) {
        char n[6];
        snprintf(n, sizeof n, "%d", 88 + i / 5 * 4);
        int nx = x - g.getStrWidth(n) / 2;
        if (nx >= 0 && nx + g.getStrWidth(n) <= 128) g.drawStr(nx, 37, n);
      }
    }
    g.drawHLine(0, 47, 128);
    int nx = (int)(needle + 0.5f);
    g.drawVLine(nx, 26, 28);
    g.drawVLine(nx + 1, 26, 28);
    g.setFont(u8g2_font_5x8_tf);
    if (!audio.live) {
      char t[12] = "tuning...";
      t[6 + (now / 300) % 4] = 0;   // the dots come one by one
      g.drawStr((128 - g.getStrWidth("tuning...")) / 2, 63, t);
    }
  }

  /** Clears the not yet lit pixels: frac 0 nothing shows, 1 all; a fixed random order (seed). */
  void dissolve(float frac, uint32_t seed) {
    if (frac >= 1) return;
    uint32_t lim = (uint32_t)(frac * 1024);
    uint8_t *buf = g.getBufferPtr();
    for (int i = 0; i < 1024; i++) {
      uint8_t keep = 0;
      for (int b = 0; b < 8; b++)
        if ((hash32(seed + i * 8 + b) & 1023) < lim) keep |= 1 << b;
      buf[i] &= keep;
    }
  }

  /** A scene with the title (scrolling) and the clock in the strip on top. */
  void drawSceneView(int scene, uint32_t now) {
    drawScene(g, scene, now);
    g.setDrawColor(0);
    g.drawBox(0, 0, 128, 9);
    g.setDrawColor(1);
    char c[8];
    clockText(c, sizeof c, false);
    g.setFont(u8g2_font_5x8_tf);
    int cw = g.getStrWidth(c);
    g.drawStr(128 - cw, 7, c);
    g.setClipWindow(0, 0, 128 - cw - 4, 9);
    titleLine(now, 7);
    g.setMaxClipWindow();
  }

  void frame(uint32_t now);

  static void task(void *);

  // The start screen goes through the normal frame loop (redrawn and repaired like every other screen) for
  // the first 2.5 s; drawn once from setup() it stayed broken when a byte got disturbed.
  uint32_t splashUntil = 0;
  void startTask() {
    splashUntil = millis() + 2500;
    // Priority 2, as the radio decoder on the same CPU: they share it instead of the display waiting.
    xTaskCreatePinnedToCore(task, "vfd", 8192, nullptr, 2, &g_vfdTask, 1);
  }
};
static Vfd vfd;

#include "Views.h"
#include "Scenes.h"

extern bool g_apMode;
extern char g_apName[];

// g_updateAt (Radio.h): a firmware update is being written. The flash erases then hold up the cache again
// and again: a frame (fonts come from flash) took more than the watchdog's 5 s and the board restarted in
// the middle of the upload. So the display stands still then.

void Vfd::task(void *) {
  uint32_t repairAt = 0;
  esp_task_wdt_add(nullptr);
  for (;;) {
    esp_task_wdt_reset();
    uint32_t now = millis();
    if (g_updateAt && now - g_updateAt < 10000) {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
      continue;
    }
    if (g_glassDownAt) {                 // the charger was pulled: the glass waits in reset for steady 5 V
      if (now - g_glassDownAt < 600) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50)); continue; }
      g_glassDownAt = 0;
      vfd.restartGlass();
      now = repairAt = millis();
    }
    if (cfg.vfd && vfd.ready) {
      vfd.frame(now);
      if (now - repairAt > 5000) {       // a disturbed command byte is undone within 5 s
        repairAt = now;
        vfd.setupAreas(vfd.shownBright);
        vfd.flush(true);
      }
    }
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(40));   // ~25 fps, at once when the volume changes
  }
}

void Vfd::frame(uint32_t now) {
  g.clearBuffer();
  bool animNow = false;   // an animation on the glass in this frame (g_animShown, for the knob)
  bool playing = audio.live || (radio.source == SRC_RADIO ? radio.playing
                                : radio.source == SRC_AIRPLAY ? airplay.active && !airplay.paused
                                                              : host.state == Playing);
  static uint32_t lastActive = 0;
  if (playing || g_volumeOverlay) lastActive = now;
  bool idle = now - lastActive > 5000;

  // The spectrum once per frame: for the spectrum view, and for the wall visualizer if verpixeld runs it.
  if (audio.live) {
    audio.spectrum();
    sendWallSpectrum();
  }
  int level = cfg.vfdBright;   // 0 brightest .. 15 darkest
  bool burning = smoke.active();
  bool splash = !burning && (int32_t)(now - splashUntil) < 0;

  if (burning) {
    drawSmoke(now);   // before everything else
    lastActive = now;
    idle = false;
  } else if (power.leaving) {
    const char *t = (const char *)power.leaving;
    g.setFont(u8g2_font_helvB12_tf);
    g.drawStr((128 - g.getStrWidth(t)) / 2, 37, t);
    lastActive = now;
    idle = false;
  } else if (splash) {
    // Glow-on as a tube that warms up: the letters come up dot by dot, the light rises and flickers twice;
    // the emblem's waves go out one after the other.
    uint32_t t = now - (splashUntil - 2500);
    drawLogo(t);
    dissolve(t / 1000.0f, 0x51A5);
    level = max<int>(level, 15 - (int)(t / 80));
    if ((t > 300 && t < 360) || (t > 620 && t < 660)) level = 15;
  } else if (g_apMode && !menuIsOpen()) {     // the menu works without a network too: it is the way to another one
    drawLines("Wi-Fi set-up", g_apName, "open 192.168.4.1");
  } else if (WiFi.status() != WL_CONNECTED && !g_standby && !menuIsOpen()) {
    drawLines("Wi-Fi ...", cfg.ssid.c_str(), "hold knob: Setup");
  } else if (g_volumeOverlay && now - g_volumeShownAt < 1500) {
    drawVolume();
    lastActive = now;
  } else if (alarmClock.ringing) {
    drawRinging(now);
    // Brighter with the sound: from dim to the set level within the first minute.
    uint32_t t0 = now - alarmClock.ringStart;
    level = max<int>(level, 14 - (int)(t0 / 4000));
    lastActive = now;
    idle = false;
  } else if (g_standby) {
    g_volumeOverlay = false;
    drawStandby(now);
    level = max(level + 9, 12);
  } else if (menuDraw(now)) {
    lastActive = now;
    idle = false;
  } else if (wlan.relay) {
    char pw[32];
    snprintf(pw, sizeof pw, "password %s", wlan.relayPass);
    drawLines("Sign in by phone", g_apName, pw);
  } else {
    g_volumeOverlay = false;
    uint32_t tuned = radio.tunedAt;
    if (radio.source == SRC_RADIO && radio.playing && tuned && now - tuned < 1800) {
      drawTuning(now);
      idle = false;
    } else if (idle) {
      // On a holiday its scene, but 2 of 5 minutes the usual picture (nothing should stand on the glass all day).
      static int shownIdle = -1;
      static uint32_t idleSince = 0;
      int scene = festiveScene();
      if (scene >= 0 && now / 60000 % 5 >= 3 && !aroundMidnight()) scene = -1;
      if (scene < 0 && cfg.idleMode == 2) {
        // The scenes in turn, every n minutes as set (every minute when "off"); each change dissolves in.
        uint32_t every = (cfg.sceneMin ? cfg.sceneMin : 1) * 60000u;
        scene = (now / every) % RegularScenes;
      }
      if (scene < 0) shownIdle = -1;
      if (scene >= 0) {
        if (scene != shownIdle) { shownIdle = scene; idleSince = now; }
        drawSceneView(scene, now);
        if (now - idleSince < 700) dissolve((now - idleSince) / 700.0f, 0xC0FFEE + scene);
      } else if (cfg.idleMode == 1) {
        char c[8];
        clockText(c, sizeof c, false);
        viewStars(g, now, c);
        int ww = weatherWidth();
        if (ww) {
          // Under the drifting clock, on its own dark patch.
          int wx = constrain(g_starsClock[0] + (g_starsClock[2] - ww) / 2, 0, 128 - ww);
          int wy = g_starsClock[1] + 11;
          if (wy > 63) wy = g_starsClock[1] - 17;
          g.setDrawColor(0);
          g.drawBox(wx - 2, wy - 8, ww + 4, 10);
          g.setDrawColor(1);
          weatherBadge(wx, wy);
        }
      } else {
        drawIdle(now);
      }
    } else {
      // The view as chosen; after cfg.animAfter quiet minutes while something plays, the animation (a Pioneer
      // scene), which goes on to the next scene every cfg.sceneMin minutes if set. Each change dissolves in.
      int view = cfg.view % FirstScene;
      static uint32_t animSince = 0;
      // On 24 and 31 December the scene of the day comes instead, if wanted also without a chosen animation.
      int festive = festiveScene();
      int32_t quiet = festive >= 0 && aroundMidnight() ? 10000 : (int32_t)(cfg.animAfter * 60000u);
      bool anim = (cfg.anim || festive >= 0) && playing && (int32_t)(now - g_lastKnob) > quiet;
      if (anim) {
        if (!g_animShown) animSince = now;
        animNow = true;
        int k = cfg.sceneMin ? (now - animSince) / (cfg.sceneMin * 60000u) : 0;
        int chosen = cfg.anim - 1;
        view = FirstScene + (festive >= 0 ? festive : chosen >= RegularScenes ? chosen : (chosen + k) % RegularScenes);
      }
      if (g_previewView >= 0 && (int32_t)(now - g_previewUntil) < 0) view = g_previewView;
      else g_previewMidnight = 0;
      static int shownView = -1;
      static uint32_t viewSince = 0;
      if (view != shownView) { shownView = view; viewSince = now; }
      if (view >= FirstScene) drawSceneView(view - FirstScene, now);
      else switch (view) {
        case 1: viewVu(g, now); break;
        case 2: viewLevel(g, now); break;
        case 3: viewSpectrum(g, now); break;
        case 4: viewScope(g, now); break;
        case 5: viewGonio(g, now); break;
        case 6: drawBigClock(now); break;
        default: drawPlaying(now); break;
      }
      if (now - viewSince < 700) dissolve((now - viewSince) / 700.0f, 0xC0FFEE + view);
    }
  }
  g_animShown = animNow;
  if (!burning) drawToast(now);

  // No shifting of the whole picture against burn-in: it pushed the last column of text off the right edge.
  // The idle and standby pictures move by themselves instead.

  // Brightness: own setting, darker when verpixeld dims the panels with the wall, darker again when idle
  // and at night (22:00 to 7:00).
  if (!splash) {
    if (host.panelBright != 0xFF && host.panelBright <= 100) level += (100 - host.panelBright) * 15 / 100;
    if (idle && !g_standby && !alarmClock.ringing) level += 6;
    struct tm t;
    if (cfg.nightDim && !alarmClock.ringing && localTm(t) && (t.tm_hour >= 22 || t.tm_hour < 7)) level += 5;
  }
  if (burning) level = 0;   // full brightness, at night too
  level = constrain(level, 0, 15);
  if (level != shownBright) cmd(0x40 | level), shownBright = level;
  flush(false);
}
