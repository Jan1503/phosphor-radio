// Small pictures for the VFD: the album cover from AirPlay and the station's logo for the radio, as
// 32 x 32 dots (128 bytes, a row of 4 bytes, the leftmost dot in the top bit, as u8g2's drawBitmap wants).
//
//   Decoding: JPEG with the TJpgDec in the S3's ROM (baseline only; it scales by 1/2..1/8 on the way),
//   PNG with the ROM's inflate (tinfl) and the five PNG filters (8 and 16 bits, palettes of 1..8 bits, gray
//   with alpha; not interlaced), ICO when it holds a PNG. Every picture is fitted into the square (letterbox
//   dark), averaged down, then:
//     cover: contrast stretched, Floyd-Steinberg dithered (a photo needs the grey of the dots);
//     logo:  laid on white (as a web page shows it), turned round when its edge is bright (the glass is
//            dark: a dark logo on white becomes a lit logo on dark), then cut at Otsu's threshold (logos are
//            mostly a few flat colours; dithering only makes them grainy).
//   A worker task on CPU 0 does the work (decoding takes 50-300 ms), so the sound and the display never wait.
//
//   Logos: radio-browser.info is asked for the station's favicon (by its stream URL, else by its name), the
//   picture is fetched (HTTP or HTTPS; redirects followed; at most 400 KB) and kept in PSRAM for 48 stations
//   (a station without one is remembered too, and asked again after 6 hours). Stations without a logo, and
//   a logo that will not decode, keep the radio mast.
#pragma once

static const int PicSize = 32, PicBytes = PicSize * PicSize / 8;

#if HAS_RADIO
#include <esp32s3/rom/tjpgd.h>
#include <esp32s3/rom/crc.h>
#include "miniz.h"
#include <WiFiClientSecure.h>
#include <mbedtls/platform.h>

// TLS takes its buffers (2 x 16 KB and more per connection) from PSRAM, as IDF's MBEDTLS_EXTERNAL_MEM_ALLOC
// would: the core is built to take them from internal RAM, of which a playing station leaves ~55 KB.
static void *tlsCalloc(size_t n, size_t size) {
  void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
static void tlsFree(void *p) { heap_caps_free(p); }

// ---------------------------------------------------------------------------------------------- decoding

/** Grey values gathered into the square: fitted (aspect kept), averaged. */
struct PicAcc {
  uint32_t sum[PicSize * PicSize];
  uint16_t cnt[PicSize * PicSize];
  int W = 0, H = 0, side = 1;
  void begin(int w, int h) {
    W = w; H = h; side = max(1, max(w, h));
    memset(sum, 0, sizeof sum);
    memset(cnt, 0, sizeof cnt);
  }
  inline void plot(int x, int y, int lum) {
    int tx = (int)(((int64_t)(x + (side - W) / 2) * PicSize) / side);
    int ty = (int)(((int64_t)(y + (side - H) / 2) * PicSize) / side);
    if ((unsigned)tx >= (unsigned)PicSize || (unsigned)ty >= (unsigned)PicSize) return;
    int i = ty * PicSize + tx;
    sum[i] += lum;
    if (cnt[i] < 65535) cnt[i]++;
  }
};

static inline int lumOf(int r, int g, int b) { return (r * 77 + g * 150 + b * 29) >> 8; }
static inline int onWhite(int lum, int a) { return (lum * a + 255 * (255 - a)) / 255; }

// ---- JPEG (ROM TJpgDec) ----
struct JpgSrc { const uint8_t *d; size_t n, pos; PicAcc *acc; };
static UINT jpgIn(JDEC *jd, BYTE *buf, UINT len) {
  JpgSrc *s = (JpgSrc *)jd->device;
  len = (UINT)min<size_t>(len, s->n - s->pos);
  if (buf) memcpy(buf, s->d + s->pos, len);
  s->pos += len;
  return len;
}
static UINT jpgOut(JDEC *jd, void *bmp, JRECT *r) {
  JpgSrc *s = (JpgSrc *)jd->device;
  const uint8_t *p = (const uint8_t *)bmp;   // RGB888
  for (int y = r->top; y <= r->bottom; y++)
    for (int x = r->left; x <= r->right; x++, p += 3) s->acc->plot(x, y, lumOf(p[0], p[1], p[2]));
  return 1;
}
static bool decodeJpeg(const uint8_t *d, size_t n, PicAcc &acc) {
  static const size_t PoolSize = 4096;
  void *pool = heap_caps_malloc(PoolSize, MALLOC_CAP_8BIT);
  if (!pool) return false;
  JDEC jd;
  JpgSrc src = {d, n, 0, &acc};
  bool ok = false;
  if (jd_prepare(&jd, jpgIn, pool, PoolSize, &src) == JDR_OK) {
    uint8_t sc = 0;   // 1/1, 1/2, 1/4, 1/8: as small as still gives 2 dots per square cell
    while (sc < 3 && (jd.width >> (sc + 1)) >= PicSize * 2 && (jd.height >> (sc + 1)) >= PicSize * 2) sc++;
    acc.begin((jd.width + (1 << sc) - 1) >> sc, (jd.height + (1 << sc) - 1) >> sc);
    ok = jd_decomp(&jd, jpgOut, sc) == JDR_OK;
  }
  free(pool);
  return ok;
}

// ---- PNG ----
static inline uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static bool decodePng(const uint8_t *d, size_t n, PicAcc &acc) {
  static const uint8_t Sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  if (n < 45 || memcmp(d, Sig, 8)) return false;
  uint32_t W = 0, H = 0;
  uint8_t bd = 0, ct = 0, il = 0;
  uint8_t pal[256 * 3] = {0}, palA[256];
  memset(palA, 255, sizeof palA);
  int trKey = -1;          // gray tRNS key
  size_t idatLen = 0;
  // First pass: header, palette, transparency, the size of the data.
  for (size_t p = 8; p + 12 <= n;) {
    uint32_t len = be32(d + p);
    const uint8_t *type = d + p + 4, *c = d + p + 8;
    if (p + 12 + len > n) break;
    if (!memcmp(type, "IHDR", 4) && len >= 13) { W = be32(c); H = be32(c + 4); bd = c[8]; ct = c[9]; il = c[12]; }
    else if (!memcmp(type, "PLTE", 4)) memcpy(pal, c, min<uint32_t>(len, sizeof pal));
    else if (!memcmp(type, "tRNS", 4)) {
      if (ct == 3) memcpy(palA, c, min<uint32_t>(len, 256));
      else if (ct == 0 && len >= 2) trKey = c[0] << 8 | c[1];
    }
    else if (!memcmp(type, "IDAT", 4)) idatLen += len;
    else if (!memcmp(type, "IEND", 4)) break;
    p += 12 + len;
  }
  int ch = ct == 0 ? 1 : ct == 2 ? 3 : ct == 3 ? 1 : ct == 4 ? 2 : ct == 6 ? 4 : 0;
  if (!W || !H || !ch || il || !idatLen || W > 2048 || H > 2048) return false;
  if (!(bd == 8 || bd == 16 || ((ct == 0 || ct == 3) && (bd == 1 || bd == 2 || bd == 4)))) return false;
  size_t bitsPP = (size_t)ch * bd, rowBytes = (W * bitsPP + 7) / 8, bpp = max<size_t>(1, bitsPP / 8);
  size_t rawLen = (rowBytes + 1) * H;
  uint8_t *idat = (uint8_t *)heap_caps_malloc(idatLen, MALLOC_CAP_SPIRAM);
  uint8_t *raw = (uint8_t *)heap_caps_malloc(rawLen, MALLOC_CAP_SPIRAM);
  bool ok = false;
  if (idat && raw) {
    size_t at = 0;
    for (size_t p = 8; p + 12 <= n;) {
      uint32_t len = be32(d + p);
      if (p + 12 + len > n) break;
      if (!memcmp(d + p + 4, "IDAT", 4)) { memcpy(idat + at, d + p + 8, len); at += len; }
      p += 12 + len;
    }
    size_t got = tinfl_decompress_mem_to_mem(raw, rawLen, idat, at, TINFL_FLAG_PARSE_ZLIB_HEADER);
    if (got == rawLen) {
      acc.begin(W, H);
      ok = true;
      uint8_t *prev = nullptr;
      for (uint32_t y = 0; y < H && ok; y++) {
        uint8_t *row = raw + y * (rowBytes + 1), f = row[0], *cur = row + 1;
        for (size_t i = 0; i < rowBytes; i++) {
          int a = i >= bpp ? cur[i - bpp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= bpp) ? prev[i - bpp] : 0;
          int v = cur[i];
          switch (f) {
            case 0: break;
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) / 2; break;
            case 4: {
              int pp = a + b - c, pa = abs(pp - a), pb = abs(pp - b), pc = abs(pp - c);
              v += (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
              break;
            }
            default: ok = false; break;
          }
          cur[i] = (uint8_t)v;
        }
        prev = cur;
        // The dots of this row.
        for (uint32_t x = 0; x < W; x++) {
          int lum, al = 255;
          if (bd < 8) {
            int shift = 8 - bd - (int)((x * bd) % 8);
            int s = (cur[(x * bd) / 8] >> shift) & ((1 << bd) - 1);
            if (ct == 3) { lum = lumOf(pal[s * 3], pal[s * 3 + 1], pal[s * 3 + 2]); al = palA[s]; }
            else { lum = s * 255 / ((1 << bd) - 1); if (s == trKey) al = 0; }
          } else {
            const uint8_t *px = cur + x * bpp;
            int step = bd / 8;   // 16 bits: the high byte
            auto smp = [&](int k) { return (int)px[k * step]; };
            switch (ct) {
              case 0: lum = smp(0); if (trKey >= 0 && (bd == 8 ? px[0] : (px[0] << 8 | px[1])) == trKey) al = 0; break;
              case 2: lum = lumOf(smp(0), smp(1), smp(2)); break;
              case 3: lum = lumOf(pal[px[0] * 3], pal[px[0] * 3 + 1], pal[px[0] * 3 + 2]); al = palA[px[0]]; break;
              case 4: lum = smp(0); al = smp(1); break;
              default: lum = lumOf(smp(0), smp(1), smp(2)); al = smp(3); break;
            }
          }
          acc.plot(x, y, onWhite(lum, al));
        }
      }
    }
  }
  free(idat);
  free(raw);
  return ok;
}

/** ICO: the biggest picture in it that is a PNG (old BMP icons are skipped). */
static bool decodeIco(const uint8_t *d, size_t n, PicAcc &acc) {
  if (n < 22 || d[0] || d[1] || d[2] != 1 || d[3]) return false;
  int count = d[4] | d[5] << 8, best = -1, bestW = -1;
  for (int i = 0; i < count && 6 + (i + 1) * 16 <= (int)n; i++) {
    const uint8_t *e = d + 6 + i * 16;
    uint32_t size = e[8] | e[9] << 8 | e[10] << 16 | (uint32_t)e[11] << 24;
    uint32_t off = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
    int w = e[0] ? e[0] : 256;
    if (off + size <= n && size > 8 && d[off] == 0x89 && w > bestW) { best = i; bestW = w; }
  }
  if (best < 0) return false;
  const uint8_t *e = d + 6 + best * 16;
  uint32_t size = e[8] | e[9] << 8 | e[10] << 16 | (uint32_t)e[11] << 24;
  uint32_t off = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
  return decodePng(d + off, size, acc);
}

/** Any of them, into the square and down to dots. false: not a picture we can read. */
/** A logo as what stands out from its background: the greys fall into three groups (Otsu with two
 *  thresholds), the groups found along the border are background, the rest is lit. A logo on two colours
 *  (N-JOY: two greens, white letters) keeps its letters; on one colour it is the same as a plain split.
 *  false if that leaves almost nothing or almost everything lit (a photo): then the plain split. */
static bool logoByBorder(const int16_t *lum, uint8_t *out) {
  static const int N = PicSize * PicSize;
  long P[257] = {0}, M[257] = {0};
  int hist[256] = {0}, n = 0;
  for (int i = 0; i < N; i++) if (lum[i] >= 0) { hist[lum[i]]++; n++; }
  if (!n) return false;
  for (int v = 0; v < 256; v++) { P[v + 1] = P[v] + hist[v]; M[v + 1] = M[v] + (long)v * hist[v]; }
  double mu = (double)M[256] / n, best = -1;
  int t1 = 85, t2 = 170;
  for (int a = 0; a < 254; a++) {
    long w0 = P[a + 1];
    if (!w0) continue;
    double d0 = (double)M[a + 1] / w0 - mu, s0 = w0 * d0 * d0;
    for (int b = a + 1; b < 255; b++) {
      long w1 = P[b + 1] - P[a + 1], w2 = n - P[b + 1];
      if (!w1 || !w2) continue;
      double d1 = (double)(M[b + 1] - M[a + 1]) / w1 - mu, d2 = (double)(M[256] - M[b + 1]) / w2 - mu;
      double s = s0 + w1 * d1 * d1 + w2 * d2 * d2;
      if (s > best) { best = s; t1 = a; t2 = b; }
    }
  }
  auto cls = [&](int v) { return v <= t1 ? 0 : v <= t2 ? 1 : 2; };
  int bc[3] = {0, 0, 0}, en = 0;
  for (int i = 0; i < N; i++) {
    if (lum[i] < 0) continue;
    int x = i % PicSize, y = i / PicSize;
    bool edge = x == 0 || y == 0 || x == PicSize - 1 || y == PicSize - 1 || lum[i - PicSize] < 0 || lum[i + PicSize] < 0;
    if (edge) { bc[cls(lum[i])]++; en++; }
  }
  bool bg[3];
  for (int c = 0; c < 3; c++) bg[c] = bc[c] * 4 >= en;
  if (bg[0] && bg[1] && bg[2]) return false;
  uint8_t bits[PicBytes] = {0};
  int lit = 0;
  for (int i = 0; i < N; i++)
    if (lum[i] >= 0 && !bg[cls(lum[i])]) { bits[(i / PicSize) * (PicSize / 8) + (i % PicSize) / 8] |= 0x80 >> (i % 8); lit++; }
  if (lit * 100 < n * 2 || lit * 100 > n * 75) return false;
  memcpy(out, bits, PicBytes);
  return true;
}

static bool decodePicture(const uint8_t *d, size_t n, bool logo, uint8_t *out) {
  PicAcc *acc = (PicAcc *)heap_caps_malloc(sizeof(PicAcc), MALLOC_CAP_SPIRAM);
  if (!acc) return false;
  bool ok = (n > 3 && d[0] == 0xFF && d[1] == 0xD8) ? decodeJpeg(d, n, *acc)
          : (n > 8 && d[0] == 0x89) ? decodePng(d, n, *acc)
          : decodeIco(d, n, *acc);
  if (ok) {
    static const int N = PicSize * PicSize;
    int16_t *lum = (int16_t *)heap_caps_malloc(N * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!lum) { free(acc); return false; }
    // The grey of every cell; cells the picture does not reach (letterbox) are -1.
    long edge = 0;
    int edgeN = 0, hist[256] = {0};
    for (int i = 0; i < N; i++) {
      lum[i] = acc->cnt[i] ? (int16_t)(acc->sum[i] / acc->cnt[i]) : -1;
      int x = i % PicSize, y = i / PicSize;
      if (lum[i] >= 0 && (x == 0 || y == 0 || x == PicSize - 1 || y == PicSize - 1 ||
                          acc->cnt[(y > 0 ? i - PicSize : i)] == 0 || acc->cnt[(y < PicSize - 1 ? i + PicSize : i)] == 0)) {
        edge += lum[i];
        edgeN++;
      }
    }
    bool invert = logo && edgeN && edge / edgeN > 128;   // a logo on white: light it on dark
    for (int i = 0; i < N; i++) {
      if (lum[i] < 0) continue;
      if (invert) lum[i] = 255 - lum[i];
      hist[lum[i]]++;
    }
    memset(out, 0, PicBytes);
    auto set = [&](int i) { out[(i / PicSize) * (PicSize / 8) + (i % PicSize) / 8] |= 0x80 >> (i % 8); };
    if (logo && logoByBorder(lum, out)) {
      // done: everything that is not the colour of the border (see logoByBorder)
    } else if (logo) {
      // Otsu: the threshold that best splits the two groups of grey.
      int total = 0;
      long sumAll = 0;
      for (int v = 0; v < 256; v++) { total += hist[v]; sumAll += (long)v * hist[v]; }
      long sumB = 0;
      int wB = 0, thr = 128;
      double best = -1;
      for (int v = 0; v < 256; v++) {
        wB += hist[v];
        if (!wB) continue;
        int wF = total - wB;
        if (!wF) break;
        sumB += (long)v * hist[v];
        double mB = (double)sumB / wB, mF = (double)(sumAll - sumB) / wF;
        double between = (double)wB * wF * (mB - mF) * (mB - mF);
        if (between > best) { best = between; thr = v; }
      }
      for (int i = 0; i < N; i++) if (lum[i] > thr) set(i);
    } else {
      // Stretch from the 3rd to the 97th percentile, then Floyd-Steinberg.
      int total = 0, lo = 0, hi = 255, acc2 = 0;
      for (int v = 0; v < 256; v++) total += hist[v];
      for (int v = 0; v < 256; v++) { acc2 += hist[v]; if (acc2 > total * 3 / 100) { lo = v; break; } }
      acc2 = 0;
      for (int v = 255; v >= 0; v--) { acc2 += hist[v]; if (acc2 > total * 3 / 100) { hi = v; break; } }
      if (hi <= lo) hi = lo + 1;
      for (int i = 0; i < N; i++) if (lum[i] >= 0) lum[i] = (int16_t)constrain((lum[i] - lo) * 255 / (hi - lo), 0, 255);
      for (int y = 0; y < PicSize; y++)
        for (int x = 0; x < PicSize; x++) {
          int i = y * PicSize + x;
          if (lum[i] < 0) continue;
          int v = lum[i], o = v >= 128 ? 255 : 0, e = v - o;
          if (o) set(i);
          auto spread = [&](int xx, int yy, int w) {
            if (xx < 0 || xx >= PicSize || yy >= PicSize) return;
            int j = yy * PicSize + xx;
            if (lum[j] >= 0) lum[j] = (int16_t)constrain(lum[j] + e * w / 16, -0, 255);
          };
          spread(x + 1, y, 7); spread(x - 1, y + 1, 3); spread(x, y + 1, 5); spread(x + 1, y + 1, 1);
        }
    }
    free(lum);
  }
  free(acc);
  return ok;
}

// ------------------------------------------------------------------------------------------ the worker

struct LogoEntry {
  uint32_t key = 0;        // CRC-32 of the stream URL, 0 = free
  uint32_t at = 0;         // millis() it was looked up
  bool has = false;
  uint8_t bits[PicBytes];
};

struct Pictures {
  static const int LogoSlots = 48;
  LogoEntry *logos = nullptr;      // PSRAM
  int logoNext = 0;
  // The cover: the worker writes, the display reads (a whole picture is copied under the lock).
  uint8_t cover[PicBytes];
  volatile bool coverValid = false;
  SemaphoreHandle_t lock = nullptr;
  QueueHandle_t jobs = nullptr;
  struct Job { uint8_t kind; uint8_t *data; size_t len; char url[StUrlLen]; char name[StNameLen]; };
  enum { J_COVER, J_LOGO };
  volatile uint32_t wantedKey = 0;   // the logo asked for last (not asked twice while it is looked for)
  char lastLog[120] = "";
  char why[48] = "";                 // why the last download failed

  void begin() {
    if (psramFound()) mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree);
    logos = (LogoEntry *)heap_caps_calloc(LogoSlots, sizeof(LogoEntry), MALLOC_CAP_SPIRAM);
    lock = xSemaphoreCreateMutex();
    jobs = xQueueCreate(4, sizeof(Job *));
    if (!logos || !lock || !jobs) return;
    xTaskCreatePinnedToCore([](void *self) { ((Pictures *)self)->work(); }, "pics", 24576, this, 1, nullptr, 0);
  }

  // ---- the cover (from AirPlay; the data is the worker's to free) ----
  void setCover(uint8_t *data, size_t len) {
    if (!jobs) { free(data); return; }
    Job *j = new Job();
    j->kind = J_COVER; j->data = data; j->len = len;
    if (xQueueSend(jobs, &j, 0) != pdTRUE) { free(data); delete j; }
  }
  void clearCover() { coverValid = false; }
  bool getCover(uint8_t *out) {
    if (!coverValid || !lock) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(out, cover, PicBytes);
    xSemaphoreGive(lock);
    return true;
  }

  // ---- the station's logo ----
  static uint32_t keyOf(const char *url) { return url[0] ? crc32_le(0, (const uint8_t *)url, strlen(url)) | 1 : 0; }
  /** The logo for this station if known; asks for it (once) if not. */
  bool getLogo(const char *url, const char *name, uint8_t *out) {
    uint32_t k = keyOf(url);
    if (!k || !logos || !lock) return false;
    bool found = false, known = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int i = 0; i < LogoSlots; i++)
      if (logos[i].key == k) {
        known = millis() - logos[i].at < 6 * 3600000u || logos[i].has;
        if (logos[i].has) { memcpy(out, logos[i].bits, PicBytes); found = true; }
        break;
      }
    xSemaphoreGive(lock);
    if (!known && wantedKey != k) {
      Job *j = new Job();
      j->kind = J_LOGO; j->data = nullptr; j->len = 0;
      snprintf(j->url, sizeof j->url, "%s", url);
      snprintf(j->name, sizeof j->name, "%s", name);
      if (xQueueSend(jobs, &j, 0) == pdTRUE) wantedKey = k;
      else delete j;
    }
    return found;
  }

  void retrySoon(uint32_t k) {
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int i = 0; i < LogoSlots; i++)
      if (logos[i].key == k && !logos[i].has) logos[i].at = millis() - 6 * 3600000u + 120000u;
    xSemaphoreGive(lock);
  }

  void putLogo(uint32_t k, const uint8_t *bits) {
    xSemaphoreTake(lock, portMAX_DELAY);
    int slot = -1;
    for (int i = 0; i < LogoSlots; i++) if (logos[i].key == k) { slot = i; break; }
    if (slot < 0) { slot = logoNext; logoNext = (logoNext + 1) % LogoSlots; }
    logos[slot].key = k;
    logos[slot].at = millis();
    logos[slot].has = bits != nullptr;
    if (bits) memcpy(logos[slot].bits, bits, PicBytes);
    xSemaphoreGive(lock);
  }

  void note(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(lastLog, sizeof lastLog, fmt, ap);
    va_end(ap);
    Serial.printf("[pics] %s\n", lastLog);
  }

  void work() {
    for (;;) {
      Job *j = nullptr;
      if (xQueueReceive(jobs, &j, portMAX_DELAY) != pdTRUE || !j) continue;
      uint8_t bits[PicBytes];
      if (j->kind == J_COVER) {
        uint32_t t0 = millis();
        bool ok = decodePicture(j->data, j->len, false, bits);
        if (ok) {
          xSemaphoreTake(lock, portMAX_DELAY);
          memcpy(cover, bits, PicBytes);
          xSemaphoreGive(lock);
        }
        coverValid = ok;
        note("cover %u bytes: %s (%lu ms)", (unsigned)j->len, ok ? "ok" : "not readable", (unsigned long)(millis() - t0));
        free(j->data);
        if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
      } else {
        uint32_t k = keyOf(j->url);
        int r = fetchLogo(j->url, j->name, bits);
        putLogo(k, r > 0 ? bits : nullptr);
        // radio-browser did not answer (or Wi-Fi was gone): ask again in 2 minutes, not in 6 hours.
        if (r < 0) retrySoon(k);
        if (wantedKey == k) wantedKey = 0;
      }
      delete j;
    }
  }

  /** radio-browser's favicons for the station (by its URL, else by its name), different ones, at most max;
   *  -1 if no radio-browser host answered. */
  int faviconsFor(const char *url, const char *name, String *out, int max) {
    int got = 0;
    bool answered = false;
    static const char *const Hosts[] = {"de1.api.radio-browser.info", "de2.api.radio-browser.info", "all.api.radio-browser.info"};
    String paths[2] = {String("/json/stations/byurl?url=") + Radio::urlEncode(url),
                       String("/json/stations/search?limit=5&order=clickcount&reverse=true&name=") + Radio::urlEncode(name)};
    for (int q = 0; q < 2; q++) {
      if (q == 1 && !name[0]) break;
      for (const char *h : Hosts) {
        WiFiClient client;
        HTTPClient http;
        http.setTimeout(6000);
        http.setConnectTimeout(4000);
        http.setUserAgent("verpixeld-speaker/" FW_VERSION);
        http.useHTTP10(true);
        if (!http.begin(client, h, 80, paths[q])) continue;
        int code = http.GET();
        if (code != 200) { http.end(); continue; }
        JsonDocument filter;
        filter[0]["favicon"] = true;
        JsonDocument doc;
        DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
        http.end();
        if (err) continue;
        answered = true;
        for (JsonObject s : doc.as<JsonArray>()) {
          const char *f = s["favicon"] | "";
          if (!f[0] || (strncmp(f, "http://", 7) && strncmp(f, "https://", 8))) continue;
          bool dup = false;
          for (int i = 0; i < got; i++) dup |= out[i] == f;
          if (!dup && got < max) out[got++] = f;
        }
        break;   // this host answered: the next query, not the next host
      }
      if (got) break;   // found by URL: the name is not needed
    }
    return answered ? got : -1;
  }

  /** The picture behind a URL, into PSRAM (at most 400 KB). nullptr if it did not come. */
  uint8_t *download(const String &url, size_t &len) {
    static const size_t Max = 400 * 1024;
    bool tls = url.startsWith("https://");
    // TLS keeps its buffers in PSRAM (tlsCalloc); the socket and Wi-Fi still want a little internal RAM.
    if (tls && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 24000) { snprintf(why, sizeof why, "too little memory for HTTPS"); return nullptr; }
    WiFiClient plain;
    WiFiClientSecure secure;
    if (tls) secure.setInsecure();   // a public picture: nothing to protect, and no certificate store here
    HTTPClient http;
    http.setTimeout(8000);
    http.setConnectTimeout(5000);
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    http.setUserAgent("verpixeld-speaker/" FW_VERSION);
    http.useHTTP10(true);
    if (!http.begin(tls ? (WiFiClient &)secure : plain, url)) { snprintf(why, sizeof why, "bad URL"); return nullptr; }
    int code = http.GET();
    if (code != 200) {
      if (code < 0) snprintf(why, sizeof why, "%s", HTTPClient::errorToString(code).c_str());
      else snprintf(why, sizeof why, "HTTP %d", code);
      http.end();
      return nullptr;
    }
    int total = http.getSize();
    size_t cap = total > 0 ? min<size_t>(total, Max) : Max;
    uint8_t *buf = (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf) { snprintf(why, sizeof why, "no memory for %u bytes", (unsigned)cap); http.end(); return nullptr; }
    WiFiClient *s = http.getStreamPtr();
    len = 0;
    uint32_t last = millis();
    while (len < cap && millis() - last < 5000) {
      int a = s->available();
      if (a > 0) {
        int r = s->read(buf + len, min<size_t>(a, cap - len));
        if (r > 0) { len += r; last = millis(); }
      } else if (!s->connected()) {
        break;
      } else {
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    }
    http.end();
    if (!len) { free(buf); return nullptr; }
    return buf;
  }

  /** 1 found, 0 none (asked again in 6 hours), -1 could not ask (again in 2 minutes). */
  int fetchLogo(const char *url, const char *name, uint8_t *bits) {
    if (WiFi.status() != WL_CONNECTED) return -1;
    String favs[4];
    int n = faviconsFor(url, name, favs, 4);
    if (n < 0) { note("logo for %s: radio-browser not reachable", name); return -1; }
    if (!n) { note("logo for %s: none at radio-browser", name); return 0; }
    why[0] = 0;
    // The first that loads and can be read (a site may have moved its icon, or send a format not read here).
    for (int i = 0; i < n; i++) {
      size_t len = 0;
      uint8_t *data = download(favs[i], len);
      if (!data) { Serial.printf("[pics] %s: %s\n", favs[i].c_str(), why); continue; }
      bool ok = decodePicture(data, len, true, bits);
      free(data);
      if (ok) { note("logo for %s: ok (%u bytes, %d. of %d)", name, (unsigned)len, i + 1, n); return 1; }
      snprintf(why, sizeof why, "%u bytes not readable", (unsigned)len);
      Serial.printf("[pics] %s: %s\n", favs[i].c_str(), why);
    }
    note("logo for %s: none of %d usable (last: %s)", name, n, why);
    return 0;
  }
};
#else
struct Pictures {
  void begin() {}
  void setCover(uint8_t *data, size_t) { free(data); }
  void clearCover() {}
  bool getCover(uint8_t *) { return false; }
  bool getLogo(const char *, const char *, uint8_t *) { return false; }
  char lastLog[4] = "";
};
#endif
static Pictures pictures;
