// Two scenes for the holidays, drawn like the others in Scenes.h: Christmas (24 December) and New Year
// (31 December to the morning after), by themselves on these days if wanted (cfg.festive), else like any animation.
#pragma once

/** Lights the '#' of a small picture made of strings; dark is transparent. */
static void drawArt(U8G2 &g, int x, int y, const char *const *art, int rows) {
  for (int r = 0; r < rows; r++)
    for (int c = 0; art[r][c]; c++)
      if (art[r][c] == '#') g.drawPixel(x + c, y + r);
}

// ------------------------------------------------------------------------------------------ Christmas
// Snow falls on a cottage, a snowman and a tree whose lights follow the music. Now and then Santa's sleigh
// crosses the moon and writes a greeting into the sky.

static const char *const ArtDeerA[] = {
  "...........#.#",
  "..........#.#.",
  "...........##.",
  "#.........####",
  ".#######.###..",
  "..#########...",
  "..########....",
  ".##.....##....",
  "#..#...#..#...",
  "...........#..",
};
static const char *const ArtDeerB[] = {
  "...........#.#",
  "..........#.#.",
  "...........##.",
  "#.........####",
  ".#######.###..",
  "..#########...",
  "..########....",
  "...##..##.....",
  "...#.##.#.....",
  "....#..#......",
};
static const char *const ArtSleigh[] = {
  "...##...##........",
  "..####.####.......",
  ".#####..###.......",
  ".#####.#####......",
  "..####.######.....",
  "#..##.####.##....#",
  "##.######.......##",
  ".################.",
  ".###############..",
  "..#############...",
  "...#........#...#.",
  "################..",
};
static const char *const ArtHat[] = {
  "..####..",
  "..####..",
  "########",
};

static float snowY(float x) { return 57.5f - 1.8f * sinf(x * 0.05f + 0.6f) - 0.8f * sinf(x * 0.13f); }

static void smallPine(U8G2 &g, int x, int h) {
  int y = (int)snowY(x) + 1;
  g.drawLine(x, y - h, x - h / 3, y - 1);
  g.drawLine(x, y - h, x + h / 3, y - 1);
  g.drawHLine(x - h / 3, y - 1, h / 3 * 2 + 1);
  for (int k = 3; k < h - 2; k += 3) g.drawPixel(x + (k % 2 == 0 ? 1 : -1) * (k / 6), y - h + k + 1);
}

static void christmasTree(U8G2 &g, uint32_t now, float lv, int cx) {
  const int top = 23;
  // Three tiers, the lowest first: each covers what is behind it.
  g.drawBox(cx - 2, 55, 4, 4);
  for (int k = 2; k >= 0; k--) {
    int y0 = top + k * 9, y1 = y0 + 14, w = 6 + k * 4;
    g.setDrawColor(0);
    g.drawTriangle(cx, y0 - 1, cx - w, y1, cx + w, y1);
    g.setDrawColor(1);
    g.drawLine(cx, y0, cx - w, y1);
    g.drawLine(cx, y0, cx + w, y1);
    for (int x = -w; x <= w; x++) g.drawPixel(cx + x, y1 + (((x + 40) % 4 < 2) ? 0 : 1));   // snow on the boughs
  }
  // Candles and balls on every tier; they twinkle in turn, all of them at a loud beat.
  for (int i = 0; i < 15; i++) {
    int k = i < 3 ? 0 : i < 8 ? 1 : 2, n = i < 3 ? 3 : i < 8 ? 5 : 7, j = i < 3 ? i : i < 8 ? i - 3 : i - 8;
    int w = 3 + k * 4, x = cx - w + 2 * w * j / (n - 1), y = top + k * 9 + 10 + ((j == 0 || j == n - 1) ? 1 : (j % 2 == 0 ? -2 : 0));
    uint32_t turn = (now / 450 + (uint32_t)(i * 2)) % 5;
    if (turn < 3 || lv > 0.8f) g.drawBox(x, y, 2, 2);
    else g.drawPixel(x, y);
  }
  // The star on top: its rays swell.
  int s = 2 + (int)(1.4f + 1.4f * sinf(now * 0.004f));
  int sy = top - 3;
  g.drawBox(cx - 1, sy - 1, 3, 3);
  g.drawHLine(cx - s, sy, 2 * s + 1);
  g.drawVLine(cx, sy - s, 2 * s + 1);
  if (s > 3) { g.drawPixel(cx - 2, sy - 2); g.drawPixel(cx + 2, sy - 2); g.drawPixel(cx - 2, sy + 2); g.drawPixel(cx + 2, sy + 2); }
}

static void cottage(U8G2 &g, uint32_t now, float t) {
  const int x = 9, y = 46;                                // the wall's upper left corner; 24 wide
  g.setDrawColor(0);
  g.drawBox(x, y, 24, 13);
  g.drawTriangle(x + 12, y - 11, x - 4, y + 1, x + 28, y + 1);
  g.setDrawColor(1);
  g.drawBox(x + 18, y - 11, 4, 6);                        // the chimney
  for (int i = 0; i < 4; i++) {                           // its smoke: rings that rise, grow and drift off
    float p = fmodf(t * 0.28f + i * 0.25f, 1.0f);
    int px = x + 20 + (int)(p * 14 + sinf(t * 0.9f + i * 2 + p * 5)), py = y - 13 - (int)(p * 11);
    if (p < 0.8f) g.drawCircle(px, py, p < 0.3f ? 1 : 2);
  }
  for (int k = 0; k < 3; k++) {                           // thick snow on the roof
    g.drawLine(x + 12, y - 11 + k, x - 4 + k, y);
    g.drawLine(x + 12, y - 11 + k, x + 28 - k, y);
  }
  g.drawHLine(x - 4, y, 33);
  g.drawVLine(x, y, 13);
  g.drawVLine(x + 23, y, 13);
  g.drawBox(x + 3, y + 3, 6, 5);                          // a window with firelight behind its bars
  g.drawBox(x + 15, y + 3, 6, 5);
  g.setDrawColor(0);
  g.drawVLine(x + 6 - (int)(hash32(now / 180) % 5 == 0 ? 1 : 0), y + 3, 5);
  g.drawHLine(x + 3, y + 5, 6);
  g.drawVLine(x + 18, y + 3, 5);
  g.drawHLine(x + 15, y + 5, 6);
  g.setDrawColor(1);
  g.drawFrame(x + 10, y + 5, 4, 8);
  g.drawCircle(x + 12, y - 4, 1);
}

static void snowman(U8G2 &g, float t, int x) {
  int y = (int)snowY(x);
  g.drawDisc(x, y - 4, 4);
  g.drawDisc(x, y - 11, 3);
  int lift = (int)(2.5f * sinf(t * 3));                   // it waves
  g.drawLine(x + 4, y - 6, x + 9, y - 9 - lift);
  g.drawLine(x - 4, y - 6, x - 8, y - 4);
  drawArt(g, x - 4, y - 17, ArtHat, 3);
  g.setDrawColor(0);
  g.drawPixel(x - 1, y - 12);
  g.drawPixel(x + 1, y - 12);
  g.drawPixel(x, y - 6);
  g.drawPixel(x, y - 3);
  g.drawHLine(x - 3, y - 14, 7);                          // between hat and head
  g.setDrawColor(1);
  g.drawHLine(x, y - 11, 1);
}

static void sceneChristmas(U8G2 &g, uint32_t now) {
  float t = now / 1000.0f, lv = sceneLevel();
  sceneStars(g, now, 18, 36, 2412);
  g.drawDisc(72, 16, 7);                                  // the full moon

  // The sleigh, every 30 s from left to right; what it has passed is written. Later the wind takes it away.
  float c = fmodf(t, 30.0f);
  int sx = (int)(c * 24) - 62;                            // the sleigh's back
  g.setDrawColor(2);                                      // light on the dark sky, dark on the moon
  if (c < 21) {
    g.setFont(u8g2_font_7x13B_tf);
    g.setFontMode(1);
    int from = c > 18 ? (int)((c - 18) * 43) : 0, to = min(max(sx - 2, 0), 128);
    if (to > from) {
      g.setClipWindow(from, 9, to, 40);
      g.drawStr(1, 32, "Merry Christmas");
      g.setMaxClipWindow();
    }
    g.setFontMode(0);
  }
  if (sx < 128) {
    int y = 16 - (int)(5 * sinf(PI * (sx + 30) / 158.0f)) + (int)(1.5f * sinf(t * 4));
    drawArt(g, sx, y, ArtSleigh, 12);
    for (int d = 0; d < 2; d++) {
      int dy = y - 1 + (int)(1.4f * sinf(t * 7 + d * 2));
      bool a = ((now / 130 + (uint32_t)d) % 2) == 0;
      drawArt(g, sx + 24 + d * 16, dy, a ? ArtDeerA : ArtDeerB, 10);
    }
    for (int x = 18; x < 24; x++) g.drawPixel(sx + x, y + 5);           // the reins
    for (int k = 0; k < 16; k++) {                                       // a glittering trail
      uint32_t h = hash32((uint32_t)k * 57 + now / 90);
      g.drawPixel(sx - 2 - (int)(h % 34), y + 6 + (int)((h >> 8) % 11) - 3);
    }
  }
  g.setDrawColor(1);

  // The ground, then what stands on it.
  for (int x = 0; x < 128; x++) {
    int y = (int)snowY(x);
    g.setDrawColor(0);
    g.drawVLine(x, y, 64 - y);
    g.setDrawColor(1);
    g.drawPixel(x, y);
    for (int k = y + 2; k < 64; k++) if (hash32((uint32_t)(x * 131 + k)) % 9 == 0) g.drawPixel(x, k);
  }
  smallPine(g, 47, 13);
  smallPine(g, 83, 16);
  smallPine(g, 92, 11);
  cottage(g, now, t);
  snowman(g, t, 65);
  christmasTree(g, now, lv, 112);

  // Snow in three depths, the near flakes bigger and faster.
  for (int i = 0; i < 46; i++) {
    uint32_t h = hash32((uint32_t)(i * 613 + 41));
    int depth = i % 3;
    float fy = 9 + fmodf(t * (5 + depth * 5 + (h >> 4) % 4) + (h >> 8) % 55, 55.0f);
    float fx = fmodf((h >> 16) % 128 + t * (1 + depth) + 3 * sinf(t * 0.8f + i) + 256, 128.0f);
    g.drawPixel((int)fx, (int)fy);
    if (depth == 2 && i % 2 == 0) { g.drawPixel((int)fx + 1, (int)fy); g.drawPixel((int)fx, (int)fy + 1); g.drawPixel((int)fx + 1, (int)fy + 1); }
  }
}

// ------------------------------------------------------------------------------------------- New Year
// Fireworks over the roofs, more of them when it is loud. On 31 December with the time left to midnight,
// the last minute counted down in big figures; then the new year, and the sky full.

/** A line that may leave the glass (U8g2's own must not start at a negative place). */
static void spark(U8G2 &g, int x0, int y0, int x1, int y1) {
  int n = max(1, max(abs(x1 - x0), abs(y1 - y0)));
  for (int i = 0; i <= n; i++) {
    int x = x0 + (x1 - x0) * i / n, y = y0 + (y1 - y0) * i / n;
    if (x >= 0 && y >= 0) g.drawPixel(x, y);
  }
}

static const int Rockets = 11;
static uint32_t rocketCycle[Rockets];
static bool rocketOn[Rockets];

static void fireworks(U8G2 &g, float t, float lv, int density) {
  for (int i = 0; i < Rockets; i++) {
    float period = 2.5f + (i % 5) * 0.41f;
    float c = (t + i * 0.83f) / period;
    uint32_t cycle = (uint32_t)c;
    float p = c - cycle;
    if (cycle != rocketCycle[i]) {                        // decided at its start: a burst is never cut short
      rocketCycle[i] = cycle;
      rocketOn[i] = (int)(hash32(cycle * 97 + (uint32_t)i * 13) % 100) < density;
    }
    if (!rocketOn[i]) continue;
    uint32_t h = hash32(cycle * 7919 + (uint32_t)i * 104729);
    int bx = 12 + (int)(h % 104), by = 17 + (int)((h >> 8) % 17);
    if (p < 0.28f) {                                      // it climbs, slower and slower, with a glowing tail
      float q = p / 0.28f, up = 1 - (1 - q) * (1 - q);
      int x = bx + (int)(((int)((h >> 14) % 25) - 12) * (1 - up)), y = 52 - (int)((52 - by) * up);
      g.drawVLine(x, y, 3);
      for (int k = 4; k < 11; k += 2) if (hash32((uint32_t)k + (uint32_t)(t * 25)) % 3 != 0) g.drawPixel(x, y + k);
      continue;
    }
    float b = (p - 0.28f) / 0.72f;
    int kind = (int)((h >> 20) % 4);
    float R = 10 + (h >> 24) % 7 + 5 * lv;
    float fall = kind == 3 ? 17 : 8;
    if (b < 0.05f) g.drawDisc(bx, by, 3);
    int n = kind == 0 ? 34 : kind == 1 ? 28 : kind == 2 ? 24 : 16;
    for (int k = 0; k < n; k++) {
      uint32_t s = hash32(h + (uint32_t)k * 31);
      // Burnt out one by one, flickering before.
      if (b > 0.5f && (hash32(s + (uint32_t)(t * 14)) % 100) < (b - 0.5f) * 200) continue;
      float a = 6.2832f * k / n + (h % 7);
      float part = kind == 0 ? 0.35f + 0.65f * (s % 100) / 100.0f       // a peony: filled
                 : kind == 1 ? (k % 2 == 0 ? 1.0f : 0.55f)               // two rings
                 : kind == 2 ? 0.85f + 0.15f * (s % 100) / 100.0f        // a star of streaks
                 : 0.6f + 0.4f * (s % 100) / 100.0f;                     // a willow: long falling trails
      float e = 1 - expf(-4 * b), x = bx + cosf(a) * R * part * e, y = by + sinf(a) * R * part * e * 0.9f + fall * b * b;
      if (kind >= 2) {
        float b0 = max(0.0f, b - (kind == 3 ? 0.16f : 0.09f)), e0 = 1 - expf(-4 * b0);
        spark(g, (int)(bx + cosf(a) * R * part * e0), (int)(by + sinf(a) * R * part * e0 * 0.9f + fall * b0 * b0), (int)x, (int)y);
      } else {
        g.drawPixel((int)x, (int)y);
        if (b < 0.3f && k % 2 == 0) g.drawPixel((int)x + 1, (int)y);
      }
    }
  }
}

static void roofs(U8G2 &g, uint32_t now, int ground) {
  int x = 0;
  for (int i = 0; x < 128; i++) {
    uint32_t h = hash32((uint32_t)i * 7 + 20);
    int w = 7 + (int)(h % 9), ht = 4 + (int)((h >> 5) % 6), top = ground - ht;
    bool church = i == 5;
    if (church) { w = 9; top = ground - 8; }
    g.setDrawColor(0);
    g.drawBox(x, top, w, ht + 1);
    if (church || (h >> 9) % 3 == 0) g.drawTriangle(x, top, x + w - 1, top, x + w / 2, top - (church ? 9 : 4));
    g.setDrawColor(1);
    g.drawVLine(x, top, ground - top);
    g.drawVLine(x + w - 1, top, ground - top);
    if (church || (h >> 9) % 3 == 0) {
      g.drawLine(x, top, x + w / 2, top - (church ? 9 : 4));
      g.drawLine(x + w - 1, top, x + w / 2, top - (church ? 9 : 4));
    } else g.drawHLine(x, top, w);
    for (int wx = x + 2; wx < x + w - 2; wx += 3)
      for (int wy = top + 2; wy < ground - 1; wy += 3)
        if (hash32(h + (uint32_t)(wx * 31 + wy) + now / 6000) % 2 == 0) g.drawPixel(wx, wy);
    x += w;
  }
  g.drawHLine(0, ground, 128);
}

/** Text in the middle, with a dark rim that keeps it readable in front of the fireworks. */
static void rimmed(U8G2 &g, int y, const char *s) {
  int x = (128 - g.getStrWidth(s)) / 2;
  g.setFontMode(1);
  g.setDrawColor(0);
  for (int dy = -2; dy <= 2; dy += 2)
    for (int dx = -2; dx <= 2; dx += 2) g.drawStr(x + dx, y + dy, s);
  g.setDrawColor(1);
  g.drawStr(x, y, s);
  g.setFontMode(0);
}

static const float NoMidnight = 1e9f;

/** left: seconds to midnight on 31 December (below 0: since then), NoMidnight on other days; year: the new one. */
static void sceneNewYear(U8G2 &g, uint32_t now, float left, int year) {
  float t = now / 1000.0f, lv = sceneLevel();
  char s[24];
  const int ground = 52;
  bool counting = left > 0 && left <= 60;
  sceneStars(g, now, 14, 40, 3112);
  if (!counting) {
    int density = left < 0 && left > -900 ? 100 : left < 0 ? 75 : 50 + (int)(35 * lv);
    g.setClipWindow(0, 9, 128, ground);
    fireworks(g, t, lv, density);
    g.setMaxClipWindow();
  }
  roofs(g, now, ground);
  g.setDrawColor(0);
  g.drawBox(0, ground + 1, 128, 63 - ground);
  g.setDrawColor(1);
  if (counting) {
    // As the leader of an old film: the figure, and a hand that goes round once in each second.
    int sec = (int)ceilf(left);
    float part = 1 - (sec - left);                        // 1 .. 0 within the second
    snprintf(s, sizeof s, "%d", sec);
    g.setDrawColor(0);
    g.drawDisc(64, 30, 21);
    g.setDrawColor(1);
    g.drawCircle(64, 30, 20);
    for (int k = 0; k < 60; k++) {
      if (k >= part * 60) continue;
      float a = 6.2832f * k / 60 - 1.5708f;
      g.drawLine(64 + (int)(17 * cosf(a)), 30 + (int)(17 * sinf(a)), 64 + (int)(19 * cosf(a)), 30 + (int)(19 * sinf(a)));
    }
    if (sec > 9) g.setFont(u8g2_font_logisoso16_tn);
    else g.setFont(u8g2_font_logisoso20_tn);
    g.drawStr(64 - g.getStrWidth(s) / 2, sec > 9 ? 38 : 40, s);
    if (sec <= 10) {                                      // sparks from both sides for the last ten
      for (int k = 0; k < 26; k++) {
        uint32_t h = hash32((uint32_t)k + now / 60 * 71);
        float r = (h % 100) / 100.0f, a = 0.5f + (h >> 8) % 100 * 0.021f;
        int side = k % 2 == 0 ? 14 : 113, len = (int)(r * (11 - sec + 10));
        g.drawPixel(side + (int)(cosf(a) * len), 51 - (int)(sinf(a) * len));
      }
    }
    g.setFont(u8g2_font_5x8_tf);
    snprintf(s, sizeof s, "%d is coming", year);
    g.drawStr((128 - g.getStrWidth(s)) / 2, 62, s);
  } else if (left > 0 && left < NoMidnight) {
    int sec = (int)left;
    g.setFont(u8g2_font_6x10_tf);
    snprintf(s, sizeof s, "%d in %d:%02d:%02d", year, sec / 3600, sec / 60 % 60, sec % 60);
    g.drawStr((128 - g.getStrWidth(s)) / 2, 62, s);
  } else {
    // The new year in big figures: all the time in its first minutes, else every other quarter of a minute.
    if ((left < 0 && left > -300) || now / 15000 % 2 == 1) {
      g.setFont(u8g2_font_logisoso20_tn);
      snprintf(s, sizeof s, "%d", year);
      rimmed(g, 36, s);
    }
    g.setFont(u8g2_font_6x10_tf);
    g.drawStr((128 - g.getStrWidth("Happy New Year!")) / 2, 62, "Happy New Year!");
  }
}

// ------------------------------------------------------------------------------------- the right day for them

/** Seconds to midnight on 31 December, below 0 since then on 1 January, else NoMidnight; year: the new one. */
static float newYearLeft(int &year) {
  struct tm t;
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  bool known = localTm(t);
  year = !known ? 2027 : t.tm_year + 1900 + (t.tm_mon >= 6 ? 1 : 0);
  if (g_previewMidnight) return (int32_t)(g_previewMidnight - millis()) / 1000.0f;   // a test: /preview?n=14&left=20
  if (!known) return NoMidnight;
  float sod = t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec + tv.tv_usec / 1e6f;
  if (t.tm_mon == 11 && t.tm_mday == 31) return 86400 - sod;
  if (t.tm_mon == 0 && t.tm_mday == 1) return -sod - 0.001f;
  return NoMidnight;
}

/** The scene that belongs to today if the holidays are on: 24 December, 31 December until 6 in the morning; else -1. */
static int festiveScene() {
  struct tm t;
  if (!cfg.festive || !localTm(t)) return -1;
  if (t.tm_mon == 11 && t.tm_mday == 24) return RegularScenes;
  if ((t.tm_mon == 11 && t.tm_mday == 31) || (t.tm_mon == 0 && t.tm_mday == 1 && t.tm_hour < 6)) return RegularScenes + 1;
  return -1;
}

/** From a minute before midnight to ten after it the new year does not wait for a quiet knob. */
static bool aroundMidnight() {
  int year;
  float left = newYearLeft(year);
  return left < 62 && left > -600;
}
