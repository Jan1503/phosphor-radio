// Scenes: small animated pictures in the manner of 2000s car-radio displays (own motifs, not copies):
// dolphins, a flight over mountains, a city at night, underwater, a 3D spectrum landscape and a race track;
// Festive.h adds two for the holidays.
// They are drawn live from lines, arcs and a few sums of sines (no bitmaps), some follow the music.
// Each fills y 9..63; Vfd.h puts the title and the clock in the strip above.
#pragma once

static const int FirstScene = 7, SceneCount = 8;
static const int RegularScenes = 6;       // these take turns; the last two (Christmas, New Year) only when chosen or due

static uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}

/** Loudness 0..1 (RMS before the volume, -40..-6 dBFS), smoothed; 0 without sound. */
static float sceneLevel() {
  static float lv = 0;
  float target = audio.live ? constrain((dbOf(max(audio.rmsL, audio.rmsR)) + 40) / 34, 0.0f, 1.0f) : 0;
  lv += (target - lv) * (target > lv ? 0.3f : 0.05f);
  return lv;
}

/** A few stars that twinkle (fixed places, so they do not swim). */
static void sceneStars(U8G2 &g, uint32_t now, int count, int yMax, uint32_t seed) {
  for (int i = 0; i < count; i++) {
    uint32_t h = hash32(seed + i * 7919);
    int x = h % 128, y = 10 + (h >> 8) % max(1, yMax - 10);
    if (hash32(h + now / 700) % 9) g.drawPixel(x, y);
  }
}

static void sceneMoon(U8G2 &g, int x, int y, int r) {
  g.drawDisc(x, y, r);
  g.setDrawColor(0);
  g.drawDisc(x + r / 2 + 1, y - 1, r);
  g.setDrawColor(1);
}

// ------------------------------------------------------------------------------------------ dolphins
// Waves roll through; dolphins leap out in arcs (higher when it is loud) and dive back with a splash.

static float seaY(int x, float t) { return 44 + 1.5f * sinf(x * 0.12f + t * 1.8f) + 0.9f * sinf(x * 0.31f - t * 1.1f); }

static void dolphin(U8G2 &g, float hx, float hy, float ang) {
  // The body lies along the flight direction (head first), bent a little, thick in the middle.
  float ca = cosf(ang), sa = sinf(ang);
  auto at = [&](float along, float side, int &x, int &y) {
    float bend = 0.02f * along * along;                  // the tail hangs a little
    x = (int)lroundf(hx - ca * along - sa * (side + bend));
    y = (int)lroundf(hy - sa * along + ca * (side + bend));
  };
  int x, y;
  for (float s = 0; s <= 12; s += 1) {
    float r = s < 2 ? 1 : s < 8 ? 2 : 1;
    at(s, 0, x, y);
    if (r > 1) g.drawDisc(x, y, 1); else g.drawPixel(x, y);
  }
  at(-1.5f, 0, x, y);                                    // the beak
  g.drawPixel(x, y);
  int fx, fy, bx, by, tx, ty;                            // the dorsal fin on the upper side
  at(4, -2, bx, by);
  at(7, -2, tx, ty);
  at(6, -5, fx, fy);
  g.drawTriangle(bx, by, tx, ty, fx, fy);
  at(13, -3, fx, fy);                                    // the tail fluke across the body
  at(13, 3, tx, ty);
  g.drawLine(fx, fy, tx, ty);
  at(3, -1, x, y);                                       // the eye: a dark dot
  g.setDrawColor(0);
  g.drawPixel(x, y);
  g.setDrawColor(1);
}

static void sceneDolphins(U8G2 &g, uint32_t now) {
  float t = now / 1000.0f, lv = sceneLevel();
  sceneStars(g, now, 10, 30, 11);
  sceneMoon(g, 110, 18, 5);
  // The sea surface, then light dashes on the water that drift.
  int prev = (int)seaY(0, t);
  for (int x = 1; x < 128; x++) {
    int y = (int)seaY(x, t);
    g.drawLine(x - 1, prev, x, y);
    prev = y;
  }
  for (int row = 0; row < 3; row++) {
    int y = 50 + row * 5;
    float speed = 6 + row * 5;
    for (int k = 0; k < 6; k++) {
      uint32_t h = hash32(row * 31 + k);
      int len = 2 + h % 5;
      float fx = fmodf((h % 128) + t * speed * (row % 2 ? 1 : -1), 128.0f);   // negative for the left-going rows
      int x = (int)(fx < 0 ? fx + 128 : fx);
      g.drawHLine(x, y, min(len, 128 - x));
    }
  }
  // Two dolphins, each in its own rhythm; a jump takes 55 % of the cycle, the rest they swim below.
  for (int i = 0; i < 2; i++) {
    float period = 4.2f + i * 1.3f;
    float c = (t + i * 2.1f) / period;
    uint32_t cycle = (uint32_t)c;
    float p = c - cycle;
    if (p > 0.55f) continue;
    float q = p / 0.55f;
    float x0 = 8 + hash32(cycle * 13 + i) % 60, span = 46;
    float H = 12 + 14 * lv + (hash32(cycle + i * 3) % 5);
    float x = x0 + span * q, surf = seaY((int)x, t);
    float y = surf - H * sinf(PI * q);
    float ang = atan2f(-H * PI * cosf(PI * q), span);
    g.setClipWindow(0, 0, 128, (int)surf - 1);           // what is under water stays hidden
    dolphin(g, x, y, ang);
    g.setMaxClipWindow();
    // Splashes where it comes out and where it goes in.
    if (q < 0.15f || q > 0.85f) {
      float k = q < 0.15f ? q / 0.15f : (q - 0.85f) / 0.15f;
      int sx = (int)(q < 0.15f ? x0 + 3 : x0 + span - 3);
      for (int d = -2; d <= 2; d++) {
        int dx = (int)(d * (2 + k * 4)), dy = (int)(-6 * sinf(PI * k) * (1 - abs(d) * 0.2f));
        g.drawPixel(sx + dx, (int)seaY(sx, t) + dy - 1);
      }
    }
  }
}

// ----------------------------------------------------------------------------------------- mountains
// A flight past ranges of mountains: three layers that move at different speeds (parallax), stars above.

static float ridge(float x, int layer) {
  static const float base[3] = {34, 44, 55}, amp[3] = {7, 8, 5};
  float f = 0.035f + layer * 0.02f;
  return base[layer] - amp[layer] * (0.55f * sinf(x * f) + 0.3f * sinf(x * f * 2.3f + 1.3f) +
                                     0.15f * sinf(x * f * 5.1f + 2.1f) + 0.2f * fabsf(sinf(x * f * 0.7f)));
}

static void sceneMountains(U8G2 &g, uint32_t now) {
  static float pos = 0;
  static uint32_t last = 0;
  float dt = min(0.1f, (now - last) / 1000.0f);
  last = now;
  float lv = sceneLevel();
  pos += dt * (10 + 22 * lv);
  sceneStars(g, now, 16, 30, 77);
  sceneMoon(g, 24, 17, 4);
  static const float speed[3] = {0.25f, 0.55f, 1.0f};
  for (int layer = 0; layer < 3; layer++) {
    float off = pos * speed[layer];
    for (int x = 0; x < 128; x++) {
      int y = (int)ridge(x + off, layer);
      // Hide what lies behind (the black below the line), then the line or the dithered slope.
      g.setDrawColor(0);
      g.drawVLine(x, y + 1, 64 - y);
      g.setDrawColor(1);
      if (layer == 0) { if (x % 2 == 0) g.drawPixel(x, y); }
      else g.drawPixel(x, y);
      if (layer == 2) for (int yy = y + 2; yy < 64; yy += 2) if (((x + yy / 2) & 1) == 0) g.drawPixel(x, yy);
      // Snow on the peaks of the middle range.
      if (layer == 1 && y < 38) g.drawPixel(x, y + 1);
    }
  }
}

// -------------------------------------------------------------------------------------- city at night
// A skyline drifts by; windows go on and off (more of them when it is loud), a train passes now and then.

static void sceneCity(U8G2 &g, uint32_t now) {
  float t = now / 1000.0f, lv = sceneLevel();
  sceneStars(g, now, 12, 26, 5);
  sceneMoon(g, 100, 16, 4);
  int scroll = (int)(t * 5);
  // Buildings: each one's width, height and roof from its number.
  int wx = (scroll / 20) * 20 - 40;                       // start a bit left of the screen
  int bi = wx / 20;
  int x = wx - scroll;
  int lit = 20 + (int)(45 * lv);
  while (x < 128) {
    uint32_t h = hash32(bi * 2654435761U);
    int w = 8 + h % 12, ht = 12 + (h >> 4) % 30, gap = 1 + (h >> 9) % 3;
    int top = 57 - ht;
    g.setDrawColor(0);
    g.drawBox(max(0, x), top, w, 57 - top);
    g.setDrawColor(1);
    g.drawVLine(x, top, 57 - top);
    g.drawVLine(x + w - 1, top, 57 - top);
    g.drawHLine(x, top, w);
    if ((h >> 14) % 4 == 0) {                             // an antenna with a red-light blink
      g.drawVLine(x + w / 2, top - 5, 5);
      if ((now / 600 + bi) % 3 == 0) g.drawPixel(x + w / 2, top - 6);
    }
    for (int fy = top + 3; fy < 55; fy += 4)
      for (int fx = x + 2; fx < x + w - 2; fx += 3) {
        uint32_t wh = hash32(h + fx * 131 + fy * 977 + (uint32_t)(t / (3 + (h % 5))));
        if ((int)(wh % 100) < lit) g.drawHLine(fx, fy, 2);
      }
    x += w + gap;
    bi++;
  }
  // The elevated track and, every 12 s, a train with lit windows.
  g.drawHLine(0, 58, 128);
  for (int px = (int)(-fmodf(t * 5, 12)); px < 128; px += 12) g.drawVLine(px, 59, 5);
  float tp = fmodf(t, 12.0f);
  if (tp < 5) {
    int tx = (int)(140 - tp * 45);
    for (int car = 0; car < 3; car++) {
      int cx = tx + car * 17;
      g.setDrawColor(0);
      g.drawBox(cx, 51, 16, 7);
      g.setDrawColor(1);
      g.drawRFrame(cx, 51, 16, 7, 1);
      for (int k = 2; k < 14; k += 3) g.drawHLine(cx + k, 53, 2);
    }
  }
}

// --------------------------------------------------------------------------------------------- underwater
// Fish swim by, bubbles rise, light falls in from above, seaweed sways on the ground.

static void fish(U8G2 &g, int x, int y, int size, bool right) {
  int rx = 3 + size, ry = 1 + size / 2 + 1;
  g.drawFilledEllipse(x, y, rx, ry);
  int tx = right ? x - rx : x + rx, dir = right ? -1 : 1;
  g.drawTriangle(tx, y, tx + dir * (3 + size), y - 2 - size / 2, tx + dir * (3 + size), y + 2 + size / 2);
  g.setDrawColor(0);
  g.drawPixel(right ? x + rx - 2 : x - rx + 2, y - 1);   // the eye
  g.setDrawColor(1);
}

static void sceneUnderwater(U8G2 &g, uint32_t now) {
  float t = now / 1000.0f, lv = sceneLevel();
  // Light rays: dotted slanting lines that sway slowly.
  for (int i = 0; i < 3; i++) {
    float x0 = 20 + i * 42 + sinf(t * 0.3f + i) * 6;
    for (int y = 10; y < 60; y += 3) {
      int x = (int)(x0 - (y - 10) * 0.35f);
      if (x >= 0 && x < 128) g.drawPixel(x, y);
      if (x + 2 >= 0 && x + 2 < 128 && y % 6 == 1) g.drawPixel(x + 2, y);
    }
  }
  // Sand and seaweed.
  for (int x = 0; x < 128; x += 2) g.drawPixel(x, 62 + (hash32(x) % 2));
  for (int i = 0; i < 6; i++) {
    int bx = 8 + i * 22 + (int)(hash32(i) % 8), h = 12 + hash32(i + 9) % 10;
    int px = bx, py = 62;
    for (int k = 1; k <= 6; k++) {
      int nx = bx + (int)(sinf(t * 1.2f + i + k * 0.5f) * k * 0.7f), ny = 62 - h * k / 6;
      g.drawLine(px, py, nx, ny);
      px = nx;
      py = ny;
    }
  }
  // Fish: each with its own depth, size, speed and way. The way is added up frame by frame: computed as
  // time x speed, a speed that follows the loudness threw them back and forth across the glass (04.12.).
  static float way[5];
  static uint32_t last = 0;
  float dt = last ? min(0.2f, (now - last) / 1000.0f) : 0;
  last = now;
  for (int i = 0; i < 5; i++) {
    uint32_t h = hash32(i * 977 + 3);
    bool right = h & 1;
    float speed = 8 + h % 14 + lv * 10;
    int size = (h >> 3) % 3;
    float span = 128 + 40;
    way[i] = fmodf(way[i] + speed * dt, span);
    float p = fmodf(way[i] + (h >> 5) % 160, span);
    int x = right ? (int)(p - 20) : (int)(128 + 20 - p);
    int y = 16 + (h >> 9) % 36 + (int)(sinf(t * 1.5f + i) * 2);
    fish(g, x, y, size, right);
  }
  // Bubbles: up from the ground with a wobble (more of them when it is loud).
  int count = 6 + (int)(lv * 8);
  for (int i = 0; i < count; i++) {
    uint32_t h = hash32(i * 31 + 1);
    float speed = 7 + h % 9;
    float y = 62 - fmodf(t * speed + (h >> 4) % 60, 54.0f);
    int x = 10 + (h >> 10) % 108 + (int)(sinf(t * 2.5f + i) * 2);
    if (h % 3 == 0) g.drawCircle(x, (int)y, 2);
    else g.drawCircle(x, (int)y, 1);
  }
}

// ------------------------------------------------------------------------------------ 3D spectrum landscape
// The 32-band spectrum of the last second as a landscape that runs away from you; the front row is now.
// Lines are hidden behind nearer ones (floating horizon), as on the old 3D displays.

static void scene3dEq(U8G2 &g, uint32_t now) {
  static const int Hist = 14;
  static float hist[Hist][Bands32];
  static uint32_t lastRow = 0;
  static int head = 0;
  if (now - lastRow > 70) {
    lastRow = now;
    head = (head + 1) % Hist;
    for (int b = 0; b < Bands32; b++) hist[head][b] = audio.live ? audio.bands32[b] : 0;
  }
  static float top = 0.6f;
  float mx = 0;
  for (int b = 0; b < Bands32; b++) mx = max(mx, hist[head][b]);
  top = max(max(mx, top - 0.002f), 0.3f);
  int8_t horizon[128];
  memset(horizon, 64, sizeof horizon);
  for (int k = 0; k < Hist; k++) {
    const float *row = hist[(head - k + Hist) % Hist];
    float z = 1 + k * 0.22f;
    float yBase = 20 + 43 / z;
    int px = -1, py = 0;
    for (int b = 0; b < Bands32; b++) {
      float v = constrain((row[b] - (top - 0.45f)) / 0.47f, 0.0f, 1.0f);
      int x = (int)lroundf(64 + (b - 15.5f) * 3.9f / z);
      int y = (int)lroundf(yBase - v * 28 / z);
      if (px >= 0) {
        // The segment from the last band to this one, only where nothing nearer stands in front.
        int n = max(1, abs(x - px));
        for (int s = 0; s <= n; s++) {
          int xx = px + (x - px) * s / n, yy = py + (y - py) * s / n;
          if (xx < 0 || xx > 127) continue;
          if (yy < horizon[xx]) { g.drawPixel(xx, yy); horizon[xx] = (int8_t)yy; }
        }
      }
      px = x;
      py = y;
    }
  }
}

// ----------------------------------------------------------------------------------------------- race track
// A road that winds towards you; kerb stripes and marker posts rush by, faster when it is loud.

static void sceneRace(U8G2 &g, uint32_t now) {
  static float dist = 0;
  static uint32_t last = 0;
  float dt = min(0.1f, (now - last) / 1000.0f);
  last = now;
  float t = now / 1000.0f, lv = sceneLevel();
  dist += dt * (6 + 22 * lv);
  float curve = sinf(t * 0.23f) * 1.1f + sinf(t * 0.61f) * 0.4f;
  const int hz = 27;
  // Sky: a sun sitting on the horizon (it moves against the bends) and hills.
  int sunX = 64 - (int)(curve * 30);
  g.drawCircle(sunX, hz, 8, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
  for (int y = hz - 6; y < hz; y += 2) g.drawHLine(sunX - 7, y, 15);
  for (int x = 0; x < 128; x++) {
    int y = hz - 2 - (int)(3 + 3 * sinf((x + curve * 30) * 0.07f) + 2 * sinf((x + curve * 30) * 0.19f));
    g.drawPixel(x, y);
  }
  g.drawHLine(0, hz, 128);
  int prevSeg = -1;
  for (int y = hz + 1; y < 64; y++) {
    float p = (y - hz) / (float)(63 - hz);                // 0 far .. 1 near
    float z = 1.0f / max(p, 0.03f);
    float cx = 64 + curve * (1 - p) * (1 - p) * 70;
    float hw = 4 + 58 * p;
    int seg = (int)(z * 2 + dist * 2);
    bool stripe = seg % 2 == 0;
    int l = (int)(cx - hw), r = (int)(cx + hw);
    g.drawPixel(l, y);
    g.drawPixel(r, y);
    if (stripe) { g.drawPixel(l - 1, y); g.drawPixel(r + 1, y); }
    if (stripe && p > 0.15f) g.drawPixel((int)cx, y);     // the dashed middle line
    // Marker posts beside the road where every 6th segment begins.
    if (seg != prevSeg && seg % 6 == 0) {
      int ph = 2 + (int)(9 * p), off = (int)(hw + 4 + 8 * p);
      g.drawVLine((int)cx - off, y - ph, ph);
      g.drawVLine((int)cx + off, y - ph, ph);
    }
    prevSeg = seg;
  }
}

#include "Festive.h"

static void drawScene(U8G2 &g, int scene, uint32_t now) {
  switch (scene) {
    case 0: sceneDolphins(g, now); break;
    case 1: sceneMountains(g, now); break;
    case 2: sceneCity(g, now); break;
    case 3: sceneUnderwater(g, now); break;
    case 4: scene3dEq(g, now); break;
    case 6: sceneChristmas(g, now); break;
    case 7: {
      int year;
      float left = newYearLeft(year);
      sceneNewYear(g, now, left, year);
      break;
    }
    default: sceneRace(g, now); break;
  }
}
