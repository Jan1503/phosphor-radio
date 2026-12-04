// Test firmware: Noritake GU128X64-800B VFD on an ESP32-S3-Zero, serial interface.
//
// The display needs (datasheet DS-1239-0000-03):
//   - jumper J2 shorted (serial), power off while changing it
//   - 5 V logic: inputs need >= 4.0 V for high, so a level shifter sits between the 3.3 V ESP32 and CN1
//   - SPI mode 3 (SCK idles high, data taken on the rising edge), MSB first, SCK period >= 200 ns
//   - /CSS low for every single byte and high again (>= 80 ns) after it; C/D is read at the 8th rising edge
//   - after every power-up or reset: clear, wait 1 ms, then all 8 display area blocks to graphic RAM,
//     otherwise the glass stays dark (this version has no font ROM)
//
// Wiring (ESP32-S3-Zero GPIO -> level shifter A side, B side -> CN1 pin):
//   GPIO 9  SCK   -> CN1 21
//   GPIO 10 RXD   -> CN1 15 (data into the display)
//   GPIO 11 /CSS  -> CN1 23
//   GPIO 12 C/D   -> CN1 19
//   GPIO 13 /RES  -> CN1 26
//   GND           -> CN1 any even pin (2..24)
//
// Serial (USB, 115200): h for help.

#include <SPI.h>
#include <U8g2lib.h>
#include "soc/gpio_reg.h"

static const int PIN_SCK = 9;
static const int PIN_DATA = 10;
static const int PIN_CSS = 11;
static const int PIN_CD = 12;
static const int PIN_RES = 13;
static const int PIN_BOOT = 0;   // BOOT button: next test picture
static const int PIN_LED = 21;   // WS2812 on the S3-Zero

static SPIClass vfdSpi(FSPI);
static uint32_t spiHz = 500000;    // clock of the active mode; "c <kHz>" changes it (max 5000)
// Software clock is the default: the hardware SPI block did not work with the display (it likely lets SCK
// drop between bytes, so the display counts one edge too many). "bb" switches to hardware SPI for tests.
static bool bitBang = true;
static uint8_t brightness = 0;     // 0 = 100 % ... 15 = 6 % (display order)
static int picture = 0;            // 0 all on, 1 test card, 2 now playing (demo)
static const int Pictures = 3;
static uint32_t lastFlushUs = 0;
static uint32_t bytesSent = 0;
static bool spiOpen = false;        // a transaction is open (the ESP32 core locks the bus until it ends)
static uint32_t frameMs = 33;       // "f <ms>": time between frames of the moving picture
static uint32_t nextFrame = 0;      // when the next frame goes out
static const uint32_t RepairMs = 5000; // area set + display on again now and then, repairs a hit command

// U8g2 only draws into its buffer here: the SSD1306 full buffer has the same layout as the GU800 GRAM
// (8 pages of 128 bytes, one byte = 8 pixels down, bit 0 on top). The bytes go out with our own transfer.
static U8G2 g;

// ---- transfer ---------------------------------------------------------------------------------------

// Software clock: direct register writes, timed with the CPU cycle counter (all pins are below GPIO 32).
static const uint32_t M_SCK = 1u << PIN_SCK, M_DATA = 1u << PIN_DATA, M_CSS = 1u << PIN_CSS, M_CD = 1u << PIN_CD;
static uint32_t halfCycles = 240;   // CPU cycles per half clock period, from spiHz
static uint32_t gapCycles = 96;     // >= 150 ns before /CSS high, >= 80 ns /CSS high (400 ns at 240 MHz)

static inline void hi(uint32_t m) { REG_WRITE(GPIO_OUT_W1TS_REG, m); }
static inline void lo(uint32_t m) { REG_WRITE(GPIO_OUT_W1TC_REG, m); }
static inline void waitUntil(uint32_t t) { while ((int32_t)(ESP.getCycleCount() - t) < 0) {} }

static void updateTiming() {
  uint32_t cpu = getCpuFrequencyMhz() * 1000000u;
  halfCycles = cpu / (2 * spiHz);
  if (halfCycles < 30) halfCycles = 30;   // ~5 MHz at 240 MHz is the display's limit anyway
  gapCycles = cpu / 2500000;              // 400 ns
}

static void bitBangByte(uint8_t b) {
  uint32_t t = ESP.getCycleCount();
  for (int i = 7; i >= 0; i--) {
    lo(M_SCK);
    if ((b >> i) & 1) hi(M_DATA); else lo(M_DATA);
    t += halfCycles; waitUntil(t);
    hi(M_SCK);                      // taken on the rising edge; SCK ends high (idle)
    t += halfCycles; waitUntil(t);
  }
}

/** One byte with its own /CSS cycle. cmd = true: C/D high (command), false: data. */
static void sendByte(uint8_t b, bool cmd) {
  if (bitBang) {
    if (cmd) hi(M_CD); else lo(M_CD);
    lo(M_CSS);
    waitUntil(ESP.getCycleCount() + gapCycles);
    bitBangByte(b);
    waitUntil(ESP.getCycleCount() + gapCycles);
    hi(M_CSS);
    waitUntil(ESP.getCycleCount() + gapCycles);
  } else {
    digitalWrite(PIN_CD, cmd ? HIGH : LOW);
    digitalWrite(PIN_CSS, LOW);
    vfdSpi.transfer(b);
    delayMicroseconds(1);
    digitalWrite(PIN_CSS, HIGH);
    delayMicroseconds(1);
  }
  bytesSent++;
}

static void cmd(uint8_t b) { sendByte(b, true); }
static void data(uint8_t b) { sendByte(b, false); }

static void beginBus() {
  // End the open transaction first: beginTransaction() takes a lock that only endTransaction() gives back,
  // so a second beginTransaction() without it waits forever (that froze "c" and "bb").
  if (spiOpen) {
    vfdSpi.endTransaction();
    spiOpen = false;
  }
  vfdSpi.end();
  updateTiming();
  if (bitBang) {
    pinMode(PIN_SCK, OUTPUT);
    pinMode(PIN_DATA, OUTPUT);
    digitalWrite(PIN_SCK, HIGH);
  } else {
    vfdSpi.begin(PIN_SCK, -1, PIN_DATA, -1);
    vfdSpi.beginTransaction(SPISettings(spiHz, MSBFIRST, SPI_MODE3));
    spiOpen = true;
    vfdSpi.transfer(0);   // first transfer puts SCK in its idle level (high); /CSS is high, so ignored
  }
}

// ---- display ----------------------------------------------------------------------------------------

static void setBrightness(uint8_t level) {
  brightness = level & 0x0F;
  cmd(0x40 | brightness);
}

/** Graphic RAM for every area, X auto-increment, layer 0 on, brightness. Safe to repeat (does not clear). */
static void setupAreas() {
  for (uint8_t n = 0; n < 8; n++) {
    cmd(0x62);      // display area set
    cmd(n);         // block n
    data(0xFF);     // all 8 areas of the block: graphic RAM
  }
  cmd(0x84);        // address mode: X increments after each data byte
  cmd(0x24);        // layer 0 active
  cmd(0x40);        // graphic display on, normal, no AND/EXOR
  setBrightness(brightness);
}

static void initDisplay() {
  // Hardware reset, then the mandatory set-up from section 8 of the datasheet.
  // The datasheet gives no ready time after reset; 50 ms was too short (the first init after a flash
  // did not take, a second one did), so wait generously.
  digitalWrite(PIN_RES, LOW);
  delay(10);
  digitalWrite(PIN_RES, HIGH);
  delay(250);
  cmd(0x5F);        // clear both GRAM areas, home the addresses
  delay(2);         // the module ignores everything for 1 ms after a clear
  setupAreas();
  Serial.printf("[vfd] init done (%s, %u Hz)\n", bitBang ? "bit-bang" : "SPI", (unsigned)spiHz);
}

static void flush() {
  uint32_t t0 = micros();
  const uint8_t *buf = g.getBufferPtr();
  for (uint8_t page = 0; page < 8; page++) {
    cmd(0x64); cmd(0);      // X = 0
    cmd(0x60); cmd(page);   // Y = page (8 pixels high)
    const uint8_t *row = buf + page * 128;
    for (int x = 0; x < 128; x++) data(row[x]);
  }
  lastFlushUs = micros() - t0;
}

// ---- pictures ---------------------------------------------------------------------------------------

static const char *Title = "Ferry Corsten - Out Of The Blue (System F Extended Mix)";
static const char *Artist = "#CLUB CHARTS -> TOP 100";

static void drawAllOn() {
  g.clearBuffer();
  g.drawBox(0, 0, 128, 64);
}

static void drawTestCard() {
  g.clearBuffer();
  g.drawFrame(0, 0, 128, 64);
  for (int x = 4; x < 124; x += 8) g.drawVLine(x, 2, 4);              // ruler top
  for (int y = 0; y < 8; y++)                                          // checker block
    for (int x = 0; x < 8; x++)
      if ((x + y) & 1) g.drawBox(100 + x * 3, 40 + y * 2, 3, 2);
  g.setFont(u8g2_font_6x10_tf);
  g.drawStr(4, 18, "GU128X64-800B");
  g.drawStr(4, 30, "verpixeld test");
  char line[32];
  snprintf(line, sizeof line, "%s %luk", bitBang ? "bb" : "spi", (unsigned long)(spiHz / 1000));
  g.drawStr(4, 42, line);
  snprintf(line, sizeof line, "%.1f ms  b%u", lastFlushUs / 1000.0, brightness);
  g.drawStr(4, 54, line);
}

static void drawNowPlaying(uint32_t ms) {
  g.clearBuffer();
  // Title as marquee.
  g.setFont(u8g2_font_7x13B_tf);
  int w = g.getStrWidth(Title);
  int span = w + 30;
  int off = (ms / 25) % span;
  g.drawStr(-off, 11, Title);
  if (w - off < 128) g.drawStr(-off + span, 11, Title);
  // Station.
  g.setFont(u8g2_font_5x8_tf);
  g.drawStr(0, 22, Artist);
  // Time and progress bar.
  uint32_t dur = 331, pos = (ms / 1000) % dur;
  char t[16];
  snprintf(t, sizeof t, "%lu:%02lu", (unsigned long)(pos / 60), (unsigned long)(pos % 60));
  g.drawStr(0, 33, t);
  snprintf(t, sizeof t, "%lu:%02lu", (unsigned long)(dur / 60), (unsigned long)(dur % 60));
  g.drawStr(128 - g.getStrWidth(t), 33, t);
  g.drawFrame(26, 27, 76, 6);
  g.drawBox(26, 27, 76 * pos / dur, 6);
  // Spectrum, 16 bands, made up.
  for (int b = 0; b < 16; b++) {
    float v = 0.5f + 0.5f * sinf(ms / 180.0f + b * 0.7f) * cosf(ms / 410.0f + b * 0.3f);
    int h = 2 + (int)(v * 22) - b / 3;
    if (h < 1) h = 1;
    g.drawBox(b * 6, 63 - h, 5, h);
  }
  // Volume and clock.
  g.drawStr(100, 50, "V 22");
  uint32_t s = ms / 1000;
  snprintf(t, sizeof t, "%02lu:%02lu", (unsigned long)((s / 60) % 60), (unsigned long)(s % 60));
  g.drawStr(100, 62, t);
}

static void draw(uint32_t ms) {
  switch (picture) {
    case 0: drawAllOn(); break;
    case 1: drawTestCard(); break;
    default: drawNowPlaying(ms); break;
  }
}

// ---- serial commands --------------------------------------------------------------------------------

static void help() {
  Serial.println(
    "commands:\n"
    "  t        next picture (also the BOOT button): all on, test card, now playing\n"
    "  b 0..15  brightness, 0 = 100 %, 15 = 6 %\n"
    "  c <kHz>  clock, e.g. c 250, c 1000, c 4000 (max 5000)\n"
    "  bb       software clock (default) <-> hardware SPI\n"
    "  f <ms>   time between frames of the moving picture (33 = 30 fps)\n"
    "  i        reset and init the display again\n"
    "  s        status");
}

static void status() {
  Serial.printf("[vfd] %s %u Hz, picture %d, brightness %u, last frame %.2f ms, %lu bytes sent\n",
                bitBang ? "bit-bang" : "SPI", (unsigned)spiHz, picture, brightness, lastFlushUs / 1000.0,
                (unsigned long)bytesSent);
}

static void handleSerial() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    // A line ends with CR, LF or both (monitors differ).
    if (c != '\r' && c != '\n') { line += c; continue; }
    line.trim();
    if (!line.length()) continue;
    if (line == "h" || line == "?") help();
    else if (line == "t") { picture = (picture + 1) % Pictures; nextFrame = millis(); Serial.printf("[vfd] picture %d\n", picture); }
    else if (line.startsWith("b ")) { setBrightness(line.substring(2).toInt()); status(); }
    else if (line.startsWith("c ")) {
      long k = line.substring(2).toInt();
      if (k >= 10 && k <= 5000) { spiHz = k * 1000; beginBus(); status(); }
      else Serial.println("[vfd] clock 10..5000 kHz");
    }
    else if (line == "bb") { bitBang = !bitBang; beginBus(); initDisplay(); }
    else if (line == "i") initDisplay();
    else if (line.startsWith("f ")) {
      long v = line.substring(2).toInt();
      if (v >= 10 && v <= 2000) frameMs = v;
      status();
    }
    else if (line == "s") status();
    else Serial.println("? (h for help)");
    line = "";
  }
}

// ---- main -------------------------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CSS, OUTPUT);
  digitalWrite(PIN_CSS, HIGH);
  pinMode(PIN_CD, OUTPUT);
  pinMode(PIN_RES, OUTPUT);
  digitalWrite(PIN_RES, HIGH);
  pinMode(PIN_BOOT, INPUT_PULLUP);
  neopixelWrite(PIN_LED, 0, 0, 20);   // blue: starting

  u8g2_Setup_ssd1306_128x64_noname_f(g.getU8g2(), U8G2_R0, u8x8_byte_empty, u8x8_dummy_cb);

  delay(300);   // the display wants its 5 V up for < 100 ms before it is ready; give it time
  beginBus();
  initDisplay();
  delay(100);
  initDisplay();    // twice: the first one sometimes does not take right after boot
  Serial.println("Noritake GU128X64-800B test. h for help.");
  neopixelWrite(PIN_LED, 0, 20, 0);   // green: running
}

void loop() {
  handleSerial();

  static bool lastBoot = true;
  bool boot = digitalRead(PIN_BOOT);
  if (!boot && lastBoot) { picture = (picture + 1) % Pictures; nextFrame = millis(); Serial.printf("[vfd] picture %d\n", picture); }
  lastBoot = boot;

  // Fewer transfers, fewer chances for a disturbed byte: still pictures go out once a second, only the
  // "now playing" demo at the frame rate.
  static uint32_t nextRepair = 0;
  uint32_t now = millis();
  if ((int32_t)(now - nextFrame) >= 0) {
    nextFrame = now + (picture == 2 ? frameMs : 1000);
    draw(now);
    flush();
  }
  if ((int32_t)(now - nextRepair) >= 0) {
    nextRepair = now + RepairMs;
    setupAreas();
  }

  static uint32_t nextReport = 0;
  if ((int32_t)(now - nextReport) >= 0) {
    nextReport = now + 5000;
    status();
  }
}
