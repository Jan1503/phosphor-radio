// Noritake GU128X64-800B on the serial interface (jumper J2 shorted), through a 3.3 -> 5 V level shifter.
// Software clock: the S3's SPI block did not work with the display (likely lets SCK drop between bytes).
// Every byte has its own /CSS cycle; C/D is read at the 8th rising edge; MSB first; SCK idles high.
// After every reset: clear, wait, all display areas to graphic RAM (no font ROM in this version).
//
// Screens: playing (title marquee, artist/station, time bar, spectrum, volume, clock), volume overlay,
// idle clock (dimmed, moves by a pixel every few minutes), Wi-Fi set-up and status lines.
// Burn-in: this glass shows worn dots where a till printed SUBTOTAL/TOTAL (bottom area); the spectrum sits
// there, because it changes all the time.
#pragma once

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
    ready = true;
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
    char t[100];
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

  void marquee(const char *text, int y, uint32_t now, uint32_t &since, char *last, size_t lastN) {
    if (strcmp(text, last) != 0) { snprintf(last, lastN, "%s", text); since = now; }
    int w = g.getUTF8Width(text);
    if (w <= 128) { g.drawUTF8(0, y, text); return; }
    // Wait 1.5 s at the start, then scroll at 35 px/s round and round.
    int span = w + 32;
    uint32_t t = now - since;
    int off = t < 1500 ? 0 : (int)(((t - 1500) * 35 / 1000) % span);
    g.drawUTF8(-off, y, text);
    if (w - off < 128) g.drawUTF8(span - off, y, text);
  }

  static void clockText(char *out, size_t n, bool seconds) {
    int s = secondsOfDay();
    if (s < 0) { snprintf(out, n, seconds ? "--:--:--" : "--:--"); return; }
    if (seconds) snprintf(out, n, "%02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(out, n, "%02d:%02d", s / 3600, (s / 60) % 60);
  }

  void drawPlaying(uint32_t now) {
    static uint32_t titleSince = 0, artistSince = 0;
    static char lastTitle[100], lastArtist[100];
    char t[100], title[100], artist[100];
    portENTER_CRITICAL(&hostMux);
    memcpy(t, host.title, sizeof t);
    portEXIT_CRITICAL(&hostMux);
    splitTitle(t, title, sizeof title, artist, sizeof artist);
    if (!title[0]) snprintf(title, sizeof title, "%s", audio.live ? "verpixeld" : "");
    if (!artist[0] && (host.setFlags & 8)) snprintf(artist, sizeof artist, "Radio");

    g.setFont(u8g2_font_7x13B_tf);
    marquee(title, 11, now, titleSince, lastTitle, sizeof lastTitle);
    g.setFont(u8g2_font_5x8_tf);
    marquee(artist, 21, now, artistSince, lastArtist, sizeof lastArtist);

    // Time and bar (files with a length); radio and streams show only the time that runs.
    char a[12], b[12];
    uint32_t pos = positionMs() / 1000, dur = host.durMs / 1000;
    snprintf(a, sizeof a, "%lu:%02lu", (unsigned long)(pos / 60), (unsigned long)(pos % 60));
    g.drawStr(0, 32, a);
    if (dur > 0) {
      snprintf(b, sizeof b, "%lu:%02lu", (unsigned long)(dur / 60), (unsigned long)(dur % 60));
      int bw = g.getStrWidth(b);
      g.drawStr(128 - bw, 32, b);
      int x0 = g.getStrWidth(a) + 4, x1 = 128 - bw - 4;
      g.drawFrame(x0, 26, x1 - x0, 6);
      g.drawBox(x0, 26, (x1 - x0) * min<uint32_t>(pos, dur) / dur, 6);
    } else if (host.state == Paused) {
      g.drawStr(40, 32, "paused");
    }

    // Spectrum (16 bands x 6 px) over the worn area at the bottom.
    audio.spectrum();
    for (int i = 0; i < Bands; i++) {
      int h = (int)(audio.bands[i] * 24);
      if (h > 0) g.drawBox(i * 6, 64 - h, 5, h);
    }

    // Volume and clock on the right.
    char v[12], c[8];
    speakerIcon(100, 50);
    if (effectiveMute()) snprintf(v, sizeof v, "off");
    else snprintf(v, sizeof v, "%u", effectiveVolume());
    g.drawStr(107, 50, v);
    clockText(c, sizeof c, false);
    g.drawStr(100, 62, c);
  }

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

  void drawIdle(uint32_t now) {
    char c[12];
    clockText(c, sizeof c, false);
    g.setFont(u8g2_font_logisoso28_tn);
    int w = g.getStrWidth(c);
    g.drawStr((128 - w) / 2, 38, c);
    g.setFont(u8g2_font_5x8_tf);
    // Without verpixeld: the address to enter there (Settings -> Audio -> Panels).
    char line[40];
    if (millis() - host.lastSeen < 5000) snprintf(line, sizeof line, "verpixeld");
    else snprintf(line, sizeof line, "%s", WiFi.localIP().toString().c_str());
    g.drawStr((128 - g.getStrWidth(line)) / 2, 54, line);
  }

  void drawLines(const char *a, const char *b, const char *c) {
    g.setFont(u8g2_font_7x13B_tf);
    g.drawUTF8(0, 14, a);
    // 5 px wide: "verpixeld-speaker-f798" (22 characters) needs 110 of the 128 dots.
    g.setFont(u8g2_font_5x8_tf);
    g.drawUTF8(0, 34, b);
    g.drawUTF8(0, 50, c);
  }

  /** Moves the whole picture right by dx pixels (0..2): idle pictures wander to spare the glass. */
  void shift(int dx) {
    if (dx <= 0) return;
    uint8_t *buf = g.getBufferPtr();
    for (int p = 0; p < 8; p++) {
      memmove(buf + p * 128 + dx, buf + p * 128, 128 - dx);
      memset(buf + p * 128, 0, dx);
    }
  }

  void frame(uint32_t now);

  static void task(void *);

  // The start screen goes through the normal frame loop (redrawn and repaired like every other screen) for
  // the first 2.5 s; drawn once from setup() it stayed broken when a byte got disturbed.
  uint32_t splashUntil = 0;
  void startTask() {
    splashUntil = millis() + 2500;
    xTaskCreatePinnedToCore(task, "vfd", 8192, nullptr, 1, &g_vfdTask, 1);
  }
};
static Vfd vfd;

extern bool g_apMode;
extern char g_apName[];

void Vfd::task(void *) {
  uint32_t repairAt = 0;
  for (;;) {
    uint32_t now = millis();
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
  bool playing = audio.live || host.state == Playing;
  static uint32_t lastActive = 0;
  if (playing || g_volumeOverlay) lastActive = now;
  bool idle = now - lastActive > 5000;

  if ((int32_t)(now - splashUntil) < 0) {
    g.setFont(u8g2_font_helvB12_tf);
    g.drawStr((128 - g.getStrWidth("verpixeld")) / 2, 30, "verpixeld");
    g.setFont(u8g2_font_6x10_tf);
    g.drawStr((128 - g.getStrWidth("speaker " FW_VERSION)) / 2, 46, "speaker " FW_VERSION);
  } else if (g_apMode) {
    drawLines("Wi-Fi set-up", g_apName, "open 192.168.4.1");
  } else if (WiFi.status() != WL_CONNECTED) {
    drawLines("Wi-Fi ...", cfg.ssid.c_str(), "BOOT 3 s at start: set-up");
  } else if (g_volumeOverlay && now - g_volumeShownAt < 1500) {
    drawVolume();
  } else {
    g_volumeOverlay = false;
    if (idle) drawIdle(now);
    else drawPlaying(now);
  }

  // Idle: dimmer, and the picture wanders by a pixel every 3 minutes.
  if (idle && !g_apMode) shift((now / 180000) % 3);

  // Brightness: own setting, darker when verpixeld dims the panels with the wall, darker again when idle.
  int level = cfg.vfdBright;
  if (host.panelBright != 0xFF && host.panelBright <= 100) level += (100 - host.panelBright) * 15 / 100;
  if (idle) level += 6;
  level = constrain(level, 0, 15);
  if (level != shownBright) cmd(0x40 | level), shownBright = level;
  flush(false);
}
