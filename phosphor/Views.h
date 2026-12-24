// Full-screen views for the 128x64 VFD (no title): VU needles, LED level meter, 32-band spectrum,
// oscilloscope, goniometer; and the starfield for idle. All levels are taken before the volume, so the
// pictures move the same at any volume. 0 VU is -12 dBFS RMS (a usual alignment for music).
#pragma once

static inline float dbOf(float x) { return 20.0f * log10f(x + 1e-6f); }

// Every full-screen picture the display can show (Display -> View; /view?n=). 7 and up are the scenes.
static const int Views = 15;
static const char *const ViewNames[Views] = {"Now playing", "VU needles", "LED meter", "Spectrum", "Scope",
                                             "Goniometer", "Clock", "Dolphins", "Mountains", "City",
                                             "Underwater", "3D spectrum", "Race track", "Christmas",
                                             "New Year"};

static void dottedH(U8G2 &g, int x0, int x1, int y, int step) { for (int x = x0; x <= x1; x += step) g.drawPixel(x, y); }
static void dottedV(U8G2 &g, int x, int y0, int y1, int step) { for (int y = y0; y <= y1; y += step) g.drawPixel(x, y); }

// ---------------------------------------------------------------------------------------- VU needles
// Two instruments side by side. The pivot sits below the glass, as in a real meter, so the needle sweeps a
// flat arc; the scale is the VU scale (-20 .. +3, 0 VU at 71 % of the sweep) with a heavy red zone above 0.
// The needle is a damped spring: it overshoots a hair and settles, like the real thing.
struct Needle { float pos = 0, vel = 0; uint32_t clipUntil = 0; };

static float vuPos(float db) {                    // VU dB -> 0..1 of the sweep (voltage scale)
  return constrain(powf(10, db / 20) / powf(10, 3.0f / 20), 0.0f, 1.0f);
}

static void vuMeter(U8G2 &g, int x0, const char *label, float rms, float peak, Needle &n, uint32_t now) {
  const int cx = x0 + 31, py = 78;               // pivot 14 px below the glass
  const float R = 63, half = 26.0f;              // arc radius and half sweep in degrees (edges stay inside)
  auto pt = [&](float p, float r, int &x, int &y) {
    float a = (-half + 2 * half * p) * PI / 180;
    x = (int)lroundf(cx + sinf(a) * r);
    y = (int)lroundf(py - cosf(a) * r);
  };
  g.drawRFrame(x0, 0, 63, 64, 4);

  // Scale arc, ticks, numbers.
  int x, y, x2, y2;
  for (float p = 0; p <= 1.0001f; p += 0.004f) { pt(p, R, x, y); g.drawPixel(x, y); }
  static const float marks[] = {-20, -10, -7, -5, -3, -2, -1, 0, 1, 2, 3};
  for (float db : marks) {
    float p = vuPos(db);
    bool major = db == -20 || db == -7 || db == -3 || db == 0 || db == 3;   // the labelled ones
    pt(p, R, x, y);
    pt(p, R + (major ? 4 : 2), x2, y2);
    g.drawLine(x, y, x2, y2);
  }
  // Red zone: a heavy band under the arc from 0 to +3.
  for (float p = vuPos(0); p <= 1.0001f; p += 0.004f)
    for (float r = R - 3; r <= R - 1; r += 1) { pt(p, r, x, y); g.drawPixel(x, y); }
  // Digits of 3 px: 20 7 3 0 +3 (spaced so they never touch), above the ticks; "-" at the left end.
  g.setFont(u8g2_font_tom_thumb_4x6_tr);
  struct Lab { float db; const char *t; } labs[] = {{-20, "20"}, {-7, "7"}, {-3, "3"}, {0, "0"}, {3, "+3"}};
  for (auto &l : labs) {
    pt(vuPos(l.db), R + 8, x, y);
    int w = g.getStrWidth(l.t);
    g.drawStr(constrain(x - w / 2, x0 + 3, x0 + 60 - w), max(y + 2, 7), l.t);
  }
  g.drawStr(x0 + 4, 7, "-");
  // The face: "VU" in the middle, the channel and the dB mark below.
  g.setFont(u8g2_font_helvB10_tr);
  g.drawStr(cx - g.getStrWidth("VU") / 2, 42, "VU");
  g.setFont(u8g2_font_5x7_tr);
  g.drawStr(x0 + 4, 61, label);

  // Needle: spring towards the target, slight overshoot.
  float target = vuPos(dbOf(rms) + 12);
  n.vel += (target - n.pos) * 0.32f;
  n.vel *= 0.55f;
  n.pos = constrain(n.pos + n.vel, -0.03f, 1.04f);
  float a = (-half + 2 * half * n.pos) * PI / 180;
  float r1 = (py - 62) / cosf(a);                 // where the needle enters the glass at the bottom
  int bx = (int)lroundf(cx + sinf(a) * r1), by = 62;
  int tx = (int)lroundf(cx + sinf(a) * (R + 2)), ty = (int)lroundf(py - cosf(a) * (R + 2));
  g.drawLine(bx, by, tx, ty);
  g.drawLine(bx + 1, by, tx + 1, ty);               // a bold needle

  // Peak LED: near full scale (above -1 dBFS) it lights for half a second.
  if (dbOf(peak) > -1) n.clipUntil = now + 500;
  g.drawCircle(x0 + 55, 51, 3);
  if ((int32_t)(now - n.clipUntil) < 0) g.drawDisc(x0 + 55, 51, 2);
}

static void viewVu(U8G2 &g, uint32_t now) {
  static Needle l, r;
  bool on = audio.live;
  vuMeter(g, 0, "L", on ? audio.rmsL : 0, on ? audio.blockL : 0, l, now);
  vuMeter(g, 65, "R", on ? audio.rmsR : 0, on ? audio.blockR : 0, r, now);
}

// ---------------------------------------------------------------------------------- LED level meter
// Like a cassette deck: two segment bars with peak hold and a dB scale between them, the numbers below.
static const int SegX = 10, SegW = 3, SegGap = 1, Segs = 29;
// The scale is stretched near 0 dB, as on a deck: -40 .. -20 takes 30 %, -20 .. -10 25 %, -10 .. -3 25 %,
// -3 .. 0 10 %, 0 .. +3 10 %.
static const float ScaleDb[] = {-40, -20, -10, -3, 0, 3};
static const float ScalePos[] = {0, 0.30f, 0.55f, 0.80f, 0.90f, 1.0f};
static float dbToPos(float db) {
  if (db <= ScaleDb[0]) return 0;
  for (int i = 1; i < 6; i++)
    if (db <= ScaleDb[i]) return ScalePos[i - 1] + (db - ScaleDb[i - 1]) / (ScaleDb[i] - ScaleDb[i - 1]) * (ScalePos[i] - ScalePos[i - 1]);
  return 1;
}
static float posToDb(float p) {
  for (int i = 1; i < 6; i++)
    if (p <= ScalePos[i]) return ScaleDb[i - 1] + (p - ScalePos[i - 1]) / (ScalePos[i] - ScalePos[i - 1]) * (ScaleDb[i] - ScaleDb[i - 1]);
  return 3;
}
static float segDb(int i) { return posToDb((i + 1) / (float)Segs); }
static int dbSeg(float db) { return (int)floorf(dbToPos(db) * Segs + 0.0001f) - 1; }

static void ledBar(U8G2 &g, int y, int h, float db, float holdDb) {
  int lit = dbSeg(db), hold = dbSeg(holdDb);
  for (int i = 0; i < Segs; i++) {
    int x = SegX + i * (SegW + SegGap);
    bool red = segDb(i) > 0;
    if (i <= lit) g.drawBox(x, y, SegW, h);
    else if (i == hold) g.drawBox(x, y, SegW, h);
    else if (red) g.drawFrame(x, y, SegW, h);        // the red end shows its outline even when off
    else g.drawPixel(x + 1, y + h - 1);                  // unlit segments: a dot, the grid stays visible
  }
}

struct LevelState { float db = -60, hold = -60; uint32_t holdAt = 0; float maxDb = -60; uint32_t maxAt = 0; };

static void levelFollow(LevelState &s, float peak, uint32_t now) {
  float db = dbOf(peak);
  if (db > s.db) s.db = db; else s.db -= 1.2f;              // falls about 30 dB per second
  if (db >= s.hold) { s.hold = db; s.holdAt = now; }
  else if (now - s.holdAt > 1200) s.hold -= 1.0f;          // the hold segment drops after 1.2 s
  if (db > s.maxDb || now - s.maxAt > 3000) { s.maxDb = db; s.maxAt = now; }
}

static void viewLevel(U8G2 &g, uint32_t now) {
  static LevelState l, r;
  levelFollow(l, audio.live ? audio.blockL : 0, now);
  levelFollow(r, audio.live ? audio.blockR : 0, now);
  g.setFont(u8g2_font_6x10_tr);
  g.drawStr(1, 16, "L");
  g.drawStr(1, 50, "R");
  ledBar(g, 4, 15, l.db, l.hold);
  ledBar(g, 38, 15, r.db, r.hold);
  // The scale between the bars.
  g.setFont(u8g2_font_4x6_tr);
  static const int marks[] = {-40, -20, -10, -6, -3, 0, 3};
  for (int m : marks) {
    int i = dbSeg((float)m);
    int x = SegX + max(0, i) * (SegW + SegGap) + 1;
    g.drawVLine(x, 21, 2);
    g.drawVLine(x, 34, 2);
    char t[6];
    snprintf(t, sizeof t, m > 0 ? "+%d" : "%d", m);
    int w = g.getStrWidth(t);
    g.drawStr(constrain(x - w / 2 + 1, 9, 127 - w), 31, t);
  }
  // Peak readout of the last 3 s.
  char t[32];
  snprintf(t, sizeof t, "PEAK  L %5.1f   R %5.1f dB", max(-60.0f, l.maxDb), max(-60.0f, r.maxDb));
  g.drawStr(1, 63, t);
}

// -------------------------------------------------------------------------------- 32-band spectrum
static void viewSpectrum(U8G2 &g, uint32_t now) {
  static float peak[Bands32];
  static uint32_t peakAt[Bands32];
  // Automatic range: the loudest band sets the top; it comes down slowly (about 2 dB a second), so quiet
  // music still fills the screen and loud music does not pin every bar.
  static float top = 0.5f;
  float mx = 0;
  for (int b = 0; b < Bands32; b++) mx = max(mx, audio.bands32[b]);
  top = max(mx, top - 0.0015f);
  top = max(top, 0.25f);
  for (int b = 0; b < Bands32; b++) {
    // The top 40 % of the range (about 22 dB) fills the screen: the bars move instead of standing full.
    float v = audio.live ? constrain((audio.bands32[b] - (top - 0.4f)) / 0.42f, 0.0f, 1.0f) : 0;
    int h = (int)(v * 60);
    int x = b * 4;
    // LED columns: 2 px lit, 1 px dark.
    for (int y = 63; y > 63 - h; y -= 3) g.drawBox(x, y - 1, 3, 2);
    if (h >= peak[b]) { peak[b] = h; peakAt[b] = now; }
    else if (now - peakAt[b] > 350) peak[b] = max(0.0f, peak[b] - 1.5f);
    if (peak[b] > 1) g.drawHLine(x, 63 - (int)peak[b] - 2, 3);
  }
}

// ------------------------------------------------------------------------------------- oscilloscope
// Mono trace, triggered on a rising zero crossing so it stands still; the gain follows the music. The last
// trace stays as a dotted ghost: a little persistence, as on a tube.
static void viewScope(U8G2 &g, uint32_t now) {
  static float gain = 1;
  dottedH(g, 0, 127, 32, 4);
  for (int x = 0; x < 128; x += 32) dottedV(g, x, 0, 63, 4);
  dottedV(g, 127, 0, 63, 4);
  if (!audio.live) return;
  uint32_t end = audio.scopePos2;
  int16_t m[ScopeLen];
  for (int i = 0; i < ScopeLen; i++) {
    uint32_t k = (end + i) & (ScopeLen - 1);
    m[i] = (int16_t)(((int32_t)audio.scopeL[k] + audio.scopeR[k]) / 2);
  }
  // 3 samples per column (8 ms on screen), averaged: music is broadband, the raw trace is all hair.
  const int step = 3, span = 128 * step;
  int start = 0;
  for (int i = 1; i < ScopeLen - span; i++)
    if (m[i - 1] < -300 && m[i] >= 0) { start = i; break; }
  float pk = 1;
  int16_t avg[128];
  for (int x = 0; x < 128; x++) {
    int32_t s = 0;
    for (int k = 0; k < step; k++) s += m[start + x * step + k];
    avg[x] = (int16_t)(s / step);
    pk = max(pk, fabsf((float)avg[x]));
  }
  gain = gain * 0.8f + (27.0f / pk) * 0.2f;
  float gNow = min(gain, 29.0f / pk);              // never past the edge, even while the gain settles
  int8_t ys[128];
  for (int x = 0; x < 128; x++) ys[x] = (int8_t)constrain(32 - (int)(avg[x] * gNow), 1, 62);
  for (int x = 1; x < 128; x++) g.drawLine(x - 1, ys[x - 1], x, ys[x]);
}

// --------------------------------------------------------------------------------------- goniometer
// Stereo as a figure: mid (L+R) up, side (L-R) across. Mono is a vertical line, wide stereo a round cloud,
// out of phase lies flat. Beside it: L and R level, and the correlation from -1 to +1.
static void viewGonio(U8G2 &g, uint32_t now) {
  static float gain = 1, corr = 0;
  const int cx = 64, cy = 32;
  // Guides: the L and R axes (diagonals), M (vertical), S (horizontal), dotted.
  for (int d = -30; d <= 30; d += 3) { g.drawPixel(cx + d, cy - d); g.drawPixel(cx + d, cy + d); }
  dottedV(g, cx, 1, 63, 4);
  dottedH(g, cx - 31, cx + 31, cy, 4);
  g.setFont(u8g2_font_4x6_tr);
  g.drawStr(cx - 33, 6, "L");
  g.drawStr(cx + 30, 6, "R");
  g.drawStr(cx + 2, 6, "M");
  if (audio.live) {
    uint32_t end = audio.scopePos2;
    float pk = 1, sLR = 0, sLL = 0, sRR = 0;
    for (int i = 0; i < ScopeLen; i++) {
      uint32_t k = (end + i) & (ScopeLen - 1);
      float l = audio.scopeL[k], r = audio.scopeR[k];
      pk = max(pk, max(fabsf(l), fabsf(r)));
      sLR += l * r; sLL += l * l; sRR += r * r;
    }
    gain = gain * 0.9f + (28.0f / pk) * 0.1f;
    for (int i = 0; i < ScopeLen; i++) {
      uint32_t k = (end + i) & (ScopeLen - 1);
      float l = audio.scopeL[k], r = audio.scopeR[k];
      int x = cx + (int)((l - r) * 0.7071f * gain);
      int y = cy - (int)((l + r) * 0.7071f * gain);
      if (x > cx - 32 && x < cx + 32 && y >= 0 && y < 64) g.drawPixel(x, y);
    }
    float c = (sLL > 0 && sRR > 0) ? sLR / sqrtf(sLL * sRR) : 0;
    corr = corr * 0.8f + c * 0.2f;
  }
  // Left: L and R level as segment columns.
  static float lv = 0, rv = 0;
  lv = max(audio.live ? audio.blockL : 0.0f, lv * 0.9f);
  rv = max(audio.live ? audio.blockR : 0.0f, rv * 0.9f);
  for (int s = 0; s < 2; s++) {
    float v = constrain((dbOf(s ? rv : lv) + 40) / 40, 0.0f, 1.0f);
    int h = (int)(v * 54), x = 6 + s * 10;
    g.drawFrame(x - 1, 8, 7, 56);
    for (int y = 62; y > 62 - h; y -= 3) g.drawBox(x + 1, y - 1, 3, 2);
    g.drawStr(x + 1, 6, s ? "R" : "L");
  }
  // Right: correlation, +1 on top.
  int bx = 112;
  g.drawFrame(bx, 8, 7, 56);
  g.drawHLine(bx - 2, 35, 11);
  int y = 35 - (int)(constrain(corr, -1.0f, 1.0f) * 26);
  g.drawBox(bx + 1, min(y, 35), 5, abs(y - 35) + 1);
  g.drawStr(bx - 1, 6, "+1");
}

// -------------------------------------------------------------------------------- idle: starfield
// A slow flight through stars with a small clock that drifts along: everything moves, nothing burns in.
struct Star { float x, y, z; };

static int g_starsClock[3];   // x, baseline, width of the drifting clock in the last frame
static void viewStars(U8G2 &g, uint32_t now, const char *clock) {
  static Star st[56];
  static bool init = false;
  static uint32_t last = 0;
  if (!init) {
    for (auto &s : st) { s.x = random(-1000, 1000) / 10.0f; s.y = random(-600, 600) / 10.0f; s.z = random(5, 100); }
    init = true;
  }
  float dt = min(0.1f, (now - last) / 1000.0f);
  last = now;
  for (auto &s : st) {
    s.z -= 18 * dt;
    if (s.z < 1) { s.x = random(-1000, 1000) / 10.0f; s.y = random(-600, 600) / 10.0f; s.z = 100; }
    int x = 64 + (int)(s.x * 40 / s.z), y = 32 + (int)(s.y * 40 / s.z);
    if (x < 0 || x > 127 || y < 0 || y > 63) { s.z = 0; continue; }
    g.drawPixel(x, y);
    if (s.z < 25) g.drawPixel(x + 1, y);           // near stars are bigger
    if (s.z < 12) g.drawPixel(x, y + 1), g.drawPixel(x + 1, y + 1);
  }
  // The clock drifts slowly over the screen (a Lissajous path, about 2 minutes round).
  g.setFont(u8g2_font_helvB12_tn);
  int w = g.getStrWidth(clock);
  float t = now / 1000.0f;
  int cx = (int)((128 - w) / 2 + sinf(t * 0.05f) * (128 - w - 4) / 2);
  int cy = (int)(38 + sinf(t * 0.031f) * 20);
  g.setDrawColor(0);
  g.drawBox(cx - 3, cy - 14, w + 6, 17);
  g.setDrawColor(1);
  g.drawStr(cx, cy, clock);
  g_starsClock[0] = cx; g_starsClock[1] = cy; g_starsClock[2] = w;   // the weather goes under it (Vfd.h)
}
