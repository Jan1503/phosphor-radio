// Internet radio: ESP32-audioI2S (MP3, AAC, FLAC, Opus, Vorbis; HTTP and HTTPS; playlists, HLS with PSRAM)
// decodes, its sound goes through the same player as verpixeld's (tone, volume, views, line out).
//
// The library would write to its own I2S port; it gets port 1 without pins, and audio_process_i2s() takes
// every decoded block away from it into the player's ring (Player::pushFrames waits while the ring is full,
// which paces the decoder). The library's network loop runs in its own task here; its decoder runs in the
// library's task. Everything that starts, stops or browses goes through one queue to that task, so the
// library is only ever driven from one place.
//
// Stations: favorites (NVS, up to 40, a few German ones to begin with), and lists from radio-browser.info
// (top Germany, genres) fetched on the board when the menu asks, or searched on the web page.
#pragma once
#if HAS_RADIO
#include "Audio.h"           // ESP32-audioI2S (only where it is used: 400 KB of flash)
#endif
#include <HTTPClient.h>
#include <ArduinoJson.h>

static const int FavMax = 40, FoundMax = 40;
static const int StNameLen = 48, StUrlLen = 200;
static const int TrackUrlLen = 400;   // what plays: a podcast episode's URL (tracking redirects) is often long
struct Station {
  char name[StNameLen];
  char url[StUrlLen];
};

enum Source : uint8_t { SRC_VERPIXELD = 0, SRC_RADIO = 1, SRC_AIRPLAY = 2 };   // AirPlay: while a phone plays

// The genres the menu offers (radio-browser tags).
static const int GenreCount = 10;
static const char *const Genres[GenreCount][2] = {
  {"Pop", "pop"}, {"Rock", "rock"}, {"Jazz", "jazz"}, {"Classical", "classical"}, {"Electronic", "electronic"},
  {"Chillout", "chillout"}, {"Hip-hop", "hiphop"}, {"80s", "80s"}, {"News", "news"}, {"Oldies", "oldies"}};

// A firmware update is being written (set by each piece of the upload; 10 s without one = over): the
// display stands still (Vfd.h), the music keeps its "playing" for after the restart (Music.h).
volatile uint32_t g_updateAt = 0;

// While a track is paused, turning the knob chooses where it goes on (s; -1 = not choosing).
static volatile int32_t g_seekPreview = -1;

#if HAS_RADIO
#include <WiFiClientSecure.h>
#include "lwip/sockets.h"

// Seeking in a track. The library cannot jump in a file on the network, and decoding ahead without a sound
// runs at only 1.5 to 3 times the speed (MP3 decoding is most of the CPU), so the board serves the file to
// its own decoder: the decoder asks http://127.0.0.1:5081/t.mp3, this asks the server for the file from the
// byte where that second starts (HTTP Range; a server without ranges: read and dropped), with the few
// header bytes a codec needs in front (FLAC: "fLaC" and its STREAMINFO; WAV: its header). The others (OGG) fall
// back to decoding ahead.
// M4A comes this way from its start: its AAC frames carry no mark, only a table in the file says where each one
// begins. The library does not read that table; it goes on where its decoder stopped reading, and once that is
// not the next frame it finds its way back by trial: a gap of seconds. So this reads the table and gives each
// frame an ADTS header (raw AAC as a station sends it). A connection lost on the way goes on at its frame.
// The byte for a second: the audio's start plus its share of the rest (the length from the media server or
// the feed); without a length the bitrate the decoder found.
struct RangeProxy {
  enum Kind : uint8_t { K_NONE, K_MP3, K_FLAC, K_WAV, K_M4A };
  static const uint16_t Port = 5081;
  WiFiServer *server = nullptr;
  static const size_t SrcLen = 2048;
  char *src = nullptr;              // the file (redirects already followed); PSRAM
  uint32_t offset = 0;              // the byte to start at
  uint8_t prefix[128];
  size_t prefixLen = 0;
  uint8_t *moov = nullptr;          // M4A: its header box (PSRAM) ...
  const uint8_t *sizes = nullptr;   // ... with the length of each frame in it (big endian)
  uint32_t frames = 0, firstFrame = 0;
  uint8_t asc[2] = {0, 0};          // sampling rate index, channels
  static const size_t MoovMax = 2 * 1024 * 1024;
  const char *ctype = "audio/mpeg";
  bool (*room)() = nullptr;         // has the decoder room for more?
  volatile bool serving = false;    // serve() runs (it reads the prefix)
  volatile uint32_t gen = 0;        // counts up per seek: the session before ends
  char why[48] = "";

  static uint8_t kindOf(const char *url, const char *codec) {
    char ext[8] = "";
    const char *q = strchr(url, '?');
    size_t n = q ? q - url : strlen(url);
    for (size_t i = n; i > 0 && n - i < 6; i--)
      if (url[i - 1] == '.') { snprintf(ext, sizeof ext, "%.*s", (int)(n - i), url + i); break; }
      else if (url[i - 1] == '/') break;
    for (char *c = ext; *c; c++) *c = tolower(*c);
    if (!strcmp(ext, "mp3") || !strcasecmp(codec, "MP3")) return K_MP3;
    if (!strcmp(ext, "flac") || !strcasecmp(codec, "FLAC")) return K_FLAC;
    if (!strcmp(ext, "wav") || !strcasecmp(codec, "WAV")) return K_WAV;
    if (!strcmp(ext, "m4a") || !strcmp(ext, "mp4") || !strcasecmp(codec, "M4A")) return K_M4A;
    return K_NONE;
  }

  /** One GET with a Range; follows redirects (u becomes where the file is). Returns the open request. */
  int open(HTTPClient &http, WiFiClient &plain, WiFiClientSecure &secure, String &u, uint32_t from, int32_t to) {
    int lost = 0;
    for (int hop = 0; hop < 10; hop++) {
      bool tls = u.startsWith("https://");
      if (tls) secure.setInsecure();
      http.setTimeout(8000);
      http.setConnectTimeout(5000);
      http.useHTTP10(true);
      http.setUserAgent("phosphor/" FW_VERSION);
      if (!http.begin(tls ? (WiFiClient &)secure : plain, u)) return -1;
      char r[40];
      if (to >= 0) snprintf(r, sizeof r, "bytes=%lu-%ld", (unsigned long)from, (long)to);
      else snprintf(r, sizeof r, "bytes=%lu-", (unsigned long)from);
      http.addHeader("Range", r);
      static const char *Keys[] = {"Location", "Content-Range"};
      http.collectHeaders(Keys, 2);
      int code = http.GET();
      if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
        String loc = http.header("Location");
        http.end();
        if (!loc.length()) return -1;
        if (loc.startsWith("/")) {
          int slash = u.indexOf('/', u.indexOf("//") + 2);
          loc = (slash > 0 ? u.substring(0, slash) : u) + loc;
        }
        u = loc;
        continue;
      }
      if (code < 0 && ++lost < 6) { http.end(); delay(300); continue; }   // some servers drop a connection at once
      return code;
    }
    return -1;
  }

  static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
  /** The content of the first box "name" in [p, end); its end into boxEnd. nullptr: not there. */
  static const uint8_t *box(const uint8_t *p, const uint8_t *end, const char *name, const uint8_t *&boxEnd) {
    while (p + 8 <= end) {
      uint32_t n = be32(p);
      if (n < 8 || n > (size_t)(end - p)) return nullptr;
      if (!memcmp(p + 4, name, 4)) { boxEnd = p + n; return p + 8; }
      p += n;
    }
    return nullptr;
  }

  /** n bytes from an open request into out (nullptr: dropped); false: they did not come. */
  bool readN(WiFiClient *s, uint8_t *out, uint32_t n, uint32_t waitMs = 8000) {
    uint8_t junk[256];
    uint32_t myGen = gen;
    uint32_t last = millis();
    while (n) {
      int r = s->available() > 0 ? s->read(out ? out : junk, out ? n : min<uint32_t>(n, sizeof junk)) : 0;
      if (r > 0) { if (out) out += r; n -= r; last = millis(); continue; }
      if (!s->connected() && s->available() <= 0) return false;
      if (millis() - last > waitMs || gen != myGen) return false;
      delay(2);
    }
    return true;
  }

  /** From the sample description: is it plain AAC, with which rate and channels? */
  bool readAsc(const uint8_t *t, const uint8_t *end) {
    if (end - t < 8 + 36 || memcmp(t + 12, "mp4a", 4)) return false;   // ALAC, encrypted, ...
    const uint8_t *p = t + 8;
    while (p + 4 < end && memcmp(p, "esds", 4)) p++;
    p += 8;                                                // its name, version and flags
    // Descriptors: a tag, its length (7 bits a byte), its content. 3 holds 4, 4 holds 5 (the config).
    for (int i = 0; i < 8 && p + 2 < end; i++) {
      uint8_t tag = *p++;
      uint32_t n = 0;
      for (int k = 0; k < 4 && p < end; k++) { uint8_t b = *p++; n = n << 7 | (b & 0x7F); if (!(b & 0x80)) break; }
      if (tag == 3) p += 3;
      else if (tag == 4) p += 13;
      else if (tag == 5) {
        if (n < 2 || p + 2 > end) return false;
        uint8_t type = p[0] >> 3;
        asc[0] = (p[0] & 7) << 1 | p[1] >> 7;
        asc[1] = (p[1] >> 3) & 15;
        // AAC LC, or HE-AAC (its core is LC, the decoder finds the rest); mono or stereo.
        return (type == 2 || type == 5 || type == 29) && asc[0] < 13 && (asc[1] == 1 || asc[1] == 2);
      } else p += n;
    }
    return false;
  }

  /**
   * M4A with its table (moov) in front: the table kept, offset and firstFrame = the AAC frame at second s.
   * One request. false: why says so.
   */
  bool m4aAt(String &u, uint32_t s, uint32_t &total) {
    uint32_t at = 0, mdat = 0, mdatSize = 0, moovLen = 0;
    {
      WiFiClient plain;
      WiFiClientSecure secure;
      HTTPClient http;
      int code = open(http, plain, secure, u, 0, -1);
      if (code != 206 && code != 200) { snprintf(why, sizeof why, "server says %d", code); http.end(); return false; }
      total = http.getSize() > 0 ? http.getSize() : 0;
      WiFiClient *in = http.getStreamPtr();
      uint8_t h[8];
      for (int i = 0; i < 12; i++) {
        if (!readN(in, h, 8)) { snprintf(why, sizeof why, "short read"); break; }
        uint32_t n = be32(h);
        if (!memcmp(h + 4, "mdat", 4)) { mdat = at; mdatSize = n; break; }
        if (i == 0 && memcmp(h + 4, "ftyp", 4)) { snprintf(why, sizeof why, "not M4A"); break; }
        if (n < 8 || n > MoovMax) { snprintf(why, sizeof why, "M4A header too long"); break; }
        uint8_t *to = nullptr;
        if (!memcmp(h + 4, "moov", 4) && !moov) {
          moovLen = n - 8;
          to = moov = (uint8_t *)heap_caps_malloc(moovLen + 1, MALLOC_CAP_SPIRAM);
          if (!moov) { snprintf(why, sizeof why, "no memory"); break; }
        }
        if (!readN(in, to, n - 8)) { snprintf(why, sizeof why, "short read"); break; }
        at += n;
      }
      http.end();
    }
    if (why[0]) return false;
    if (!mdat || !moov) { snprintf(why, sizeof why, "M4A table not in front"); return false; }
    const uint8_t *e = moov + moovLen, *c = moov, *t, *stblEnd;
    uint32_t delta = 0;
    scale = start = 0;
    bool aac = false;
    sizes = nullptr;
    if ((c = box(c, e, "trak", e)) && (c = box(c, e, "mdia", e))) {
      const uint8_t *x = e;
      if ((t = box(c, e, "mdhd", x)) && x - t >= 24) scale = be32(t + (t[0] == 1 ? 20 : 12));
      if ((c = box(c, e, "minf", e)) && (c = box(c, e, "stbl", stblEnd))) {
        if ((t = box(c, stblEnd, "stsd", x))) aac = readAsc(t, x);
        if ((t = box(c, stblEnd, "stts", x)) && x - t >= 16) delta = be32(t + 12);
        if ((t = box(c, stblEnd, "stco", x)) && x - t >= 12) start = be32(t + 8);
        if ((t = box(c, stblEnd, "stsz", x)) && x - t >= 12 && be32(t + 4) == 0) {
          frames = be32(t + 8);
          if (frames <= (size_t)(x - t - 12) / 4) sizes = t + 12;
        }
      }
    }
    if (!aac) { snprintf(why, sizeof why, "M4A without plain AAC"); return false; }
    if (!sizes || !scale || !delta || start < mdat + 8 || start > mdat + 16) { snprintf(why, sizeof why, "M4A table not readable"); return false; }
    perFrame = delta;
    fileEnd = total;
    dataEnd = mdatSize >= 8 ? mdat + mdatSize : 0;
    return frameAt(s);
  }
  uint32_t scale = 0, perFrame = 0, start = 0, fileEnd = 0, dataEnd = 0;   // of the table kept
  String tableOf;                   // whose table it is: seeking again needs no request for it

  bool frameAt(uint32_t s) {
    firstFrame = (uint32_t)((uint64_t)s * scale / perFrame);
    uint64_t before = 0, all = 0;
    for (uint32_t i = 0; i < frames; i++) {
      uint32_t n = be32(sizes + 4 * i);
      if (n + 7 > AacBuf / 2) { snprintf(why, sizeof why, "M4A frame too long"); return false; }
      if (i < firstFrame) before += n;
      all += n;
    }
    // One sound track in one piece, or the frames are not where the sum says.
    if (firstFrame >= frames || start + all > fileEnd || (dataEnd && start + all > dataEnd)) {
      snprintf(why, sizeof why, firstFrame >= frames ? "past the end" : "M4A not in one piece");
      return false;
    }
    if (!aacBuf) aacBuf = (uint8_t *)heap_caps_malloc(AacBuf, MALLOC_CAP_SPIRAM);
    if (!aacBuf) { snprintf(why, sizeof why, "no memory"); return false; }
    offset = start + (uint32_t)before;
    size = (uint32_t)(all - before) + 7 * (frames - firstFrame);
    return true;
  }
  static const size_t AacBuf = 4096;
  uint8_t *aacBuf = nullptr;        // PSRAM
  uint32_t size = 0;                // what the decoder gets in all

  /** The frames from firstFrame on, each with its ADTS header. */
  void serveAac(int fd, uint32_t myGen) {
    uint32_t i = firstFrame, pos = offset, opened = 0;
    for (int fails = 0; i < frames && gen == myGen && fails < 8; fails++) {
      if (opened++) { Serial.printf("[seek] connection lost at frame %lu of %lu, again\n", (unsigned long)i, (unsigned long)frames); reopened++; delay(200); }
      String u = src;
      WiFiClient plain;
      WiFiClientSecure secure;
      HTTPClient http;
      int code = open(http, plain, secure, u, pos, -1);
      WiFiClient *in = http.getStreamPtr();
      if ((code != 206 && code != 200) || !in || (code == 200 && pos && !readN(in, nullptr, pos))) { http.end(); continue; }
      size_t fill = 0;
      while (i < frames && gen == myGen) {
        uint32_t n = be32(sizes + 4 * i);
        uint8_t *b = aacBuf + fill;
        if (!readN(in, b + 7, n, 3500)) break;       // stalled: a new connection, the decoder holds some 14 s
        uint32_t len = n + 7;
        // MPEG-2 (0xF9): for MPEG-4 the decoder's old-format setting expects two more bits here.
        b[0] = 0xFF; b[1] = 0xF9;
        b[2] = 1 << 6 | asc[0] << 2 | asc[1] >> 2;
        b[3] = (asc[1] & 3) << 6 | len >> 11;
        b[4] = len >> 3;
        b[5] = (len & 7) << 5 | 0x1F;
        b[6] = 0xFC;
        fill += len;
        pos += n;
        i++;
        if (fill > AacBuf / 2 || in->available() <= 0) {
          if (!sendAll(fd, aacBuf, fill, myGen)) { http.end(); return; }
          fill = 0;
          fails = 0;
        }
      }
      if (fill && !sendAll(fd, aacBuf, fill, myGen)) { http.end(); return; }
      http.end();
    }
  }
  uint16_t reopened = 0;

  /** Bytes [from, from + n) of the file into out; the file's size into total. false: not read. */
  bool readAt(String &u, uint32_t from, uint8_t *out, size_t n, uint32_t &total) {
    WiFiClient plain;
    WiFiClientSecure secure;
    HTTPClient http;
    int code = open(http, plain, secure, u, from, from + n - 1);
    if (code != 206 && code != 200) { snprintf(why, sizeof why, "server says %d", code); http.end(); return false; }
    String cr = http.header("Content-Range");            // bytes 0-9/12345
    int slash = cr.lastIndexOf('/');
    total = slash > 0 ? strtoul(cr.c_str() + slash + 1, nullptr, 10) : (code == 200 ? http.getSize() : 0);
    WiFiClient *s = http.getStreamPtr();
    size_t got = 0;
    uint32_t t0 = millis();
    if (code == 200) {                                     // no ranges: read up to there
      uint8_t junk[256];
      uint32_t skip = from;
      while (skip && millis() - t0 < 20000 && (s->connected() || s->available())) {
        int r = s->read(junk, min<uint32_t>(skip, sizeof junk));
        if (r > 0) skip -= r; else delay(2);
      }
    }
    while (got < n && millis() - t0 < 8000 && (s->connected() || s->available())) {
      int r = s->read(out + got, n - got);
      if (r > 0) got += r; else delay(2);
    }
    http.end();
    if (got < n) { snprintf(why, sizeof why, "short read"); return false; }
    return true;
  }

  /**
   * Prepares a session: the file u from second s (dur = its length in s if known, bps = its bitrate if
   * known). Returns the address for the decoder, or nullptr (then decode ahead instead).
   */
  const char *prepare(const char *url, uint8_t kind, uint32_t s, uint32_t dur, uint32_t bps) {
    static char local[40];
    why[0] = 0;
    if (kind == K_NONE || WiFi.status() != WL_CONNECTED) return nullptr;
    if (!server) {
      server = new WiFiServer(Port, 2);
      server->begin();
      // Its stack in PSRAM (it never touches the flash): the internal RAM is scarce.
      static StaticTask_t tcb;
      uint8_t *stack = (uint8_t *)heap_caps_malloc(8192, MALLOC_CAP_SPIRAM);
      if (!stack || !xTaskCreateStaticPinnedToCore([](void *p) { ((RangeProxy *)p)->run(); }, "seek", 8192, this, 2,
                                                   (StackType_t *)stack, &tcb, 0)) {
        snprintf(why, sizeof why, "no task");
        return nullptr;
      }
    }
    if (!src) src = (char *)heap_caps_calloc(1, SrcLen, MALLOC_CAP_SPIRAM);
    if (!src) { snprintf(why, sizeof why, "no memory"); return nullptr; }
    gen++;                                                 // the session before stops
    String u = url;
    uint32_t total = 0, start = 0;
    uint8_t h[64];
    prefixLen = 0;
    // serve() may still send the old prefix: a moment for it to see the new gen.
    if (kind == K_M4A && sizes && tableOf == url) {
      ctype = "audio/aac";
      if (!frameAt(s)) return nullptr;
      snprintf(local, sizeof local, "http://127.0.0.1:%u/t.aac", Port);
      return local;                                        // src is still the file's address
    }
    sizes = nullptr;
    tableOf = "";
    if (moov) { for (int i = 0; i < 100 && serving; i++) delay(20); if (serving) { snprintf(why, sizeof why, "busy"); return nullptr; } free(moov); moov = nullptr; }
    if (kind == K_MP3) {
      ctype = "audio/mpeg";
      if (!readAt(u, 0, h, 10, total)) return nullptr;
      if (!memcmp(h, "ID3", 3))
        start = 10 + ((h[6] & 0x7F) << 21 | (h[7] & 0x7F) << 14 | (h[8] & 0x7F) << 7 | (h[9] & 0x7F)) + (h[5] & 0x10 ? 10 : 0);
      if (!dur && bps) dur = (uint32_t)((uint64_t)(total - start) * 8 / bps);
    } else if (kind == K_FLAC) {
      ctype = "audio/flac";
      if (!readAt(u, 0, h, 42, total) || memcmp(h, "fLaC", 4) || (h[4] & 0x7F) != 0) { if (!why[0]) snprintf(why, sizeof why, "not FLAC"); return nullptr; }
      // STREAMINFO alone, as the last block; the audio starts after all the blocks (pictures, tags).
      memcpy(prefix, h, 42);
      prefix[4] = 0x80;
      prefixLen = 42;
      uint32_t at = 4;
      for (int i = 0; i < 64; i++) {
        uint8_t b[4];
        if (!readAt(u, at, b, 4, total)) return nullptr;
        at += 4 + ((uint32_t)b[1] << 16 | b[2] << 8 | b[3]);
        if (b[0] & 0x80) break;
      }
      start = at;
    } else if (kind == K_M4A) {
      ctype = "audio/aac";
      if (!m4aAt(u, s, total)) { sizes = nullptr; return nullptr; }
      tableOf = url;
    } else {
      ctype = "audio/wav";
      if (!readAt(u, 0, h, 64, total) || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { if (!why[0]) snprintf(why, sizeof why, "not WAV"); return nullptr; }
      int d = -1;
      for (int i = 12; i + 8 <= 64; i++) if (!memcmp(h + i, "data", 4)) { d = i; break; }
      if (d < 0) { snprintf(why, sizeof why, "WAV header too long"); return nullptr; }
      start = d + 8;
      uint32_t byteRate = h[28] | h[29] << 8 | h[30] << 16 | (uint32_t)h[31] << 24;
      uint16_t align = max<uint16_t>(1, h[32] | h[33] << 8);
      uint32_t off = (uint32_t)((uint64_t)s * byteRate / align) * align;
      memcpy(prefix, h, start);
      prefixLen = start;
      uint32_t left = total > start + off ? total - start - off : 0;
      uint32_t riff = left + start - 8;
      memcpy(prefix + 4, &riff, 4);
      memcpy(prefix + d + 4, &left, 4);
      offset = start + off;
    }
    if (kind != K_WAV && kind != K_M4A) {
      if (!dur || !total || total <= start) { snprintf(why, sizeof why, "length not known"); return nullptr; }
      offset = start + (uint32_t)((uint64_t)(total - start) * min(s, dur) / dur);
    }
    if (offset >= total) { snprintf(why, sizeof why, "past the end"); return nullptr; }
    snprintf(src, SrcLen, "%s", u.c_str());
    snprintf(local, sizeof local, "http://127.0.0.1:%u/t.%s", Port, kind == K_MP3 ? "mp3" : kind == K_FLAC ? "flac" : kind == K_M4A ? "aac" : "wav");
    Serial.printf("[seek] %lu s = byte %lu of %lu\n", (unsigned long)s, (unsigned long)offset, (unsigned long)total);
    return local;
  }

  void run() {
    for (;;) {
      WiFiClient c = server->accept();
      if (!c) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
      serving = true;
      serve(c);
      serving = false;
      c.stop();
    }
  }

  /** All of it to the socket, waiting while the decoder's buffer is full; false: it went away (or a new seek). */
  bool sendAll(int fd, const uint8_t *p, size_t n, uint32_t myGen) {
    // Not into a full decoder: what it cannot take yet would wait in the internal RAM, in both sockets (11 KB).
    while (room && !room() && gen == myGen) vTaskDelay(pdMS_TO_TICKS(10));
    while (n) {
      int k = lwip_send(fd, p, n, MSG_DONTWAIT);
      if (k > 0) { p += k; n -= k; continue; }
      if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return false;
      if (gen != myGen) return false;
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    return true;
  }

  void serve(WiFiClient &c) {
    uint32_t myGen = gen;
    // The decoder's request: read to its empty line.
    uint32_t t0 = millis();
    int nl = 0;
    while (millis() - t0 < 3000 && c.connected()) {
      int ch = c.read();
      if (ch < 0) { delay(2); continue; }
      if (ch == '\n') { if (++nl == 2) break; } else if (ch != '\r') nl = 0;
    }
    char head[160];
    if (sizes) {
      int hl = snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n",
                        ctype, (unsigned long)size);
      if (sendAll(c.fd(), (const uint8_t *)head, hl, myGen)) serveAac(c.fd(), myGen);
      return;
    }
    String u = src;
    WiFiClient plain;
    WiFiClientSecure secure;
    HTTPClient http;
    int code = open(http, plain, secure, u, offset, -1);
    if (code != 206 && code != 200) { Serial.printf("[seek] server says %d\n", code); http.end(); return; }
    WiFiClient *s = http.getStreamPtr();
    int32_t left = http.getSize();
    if (code == 200) {                                     // no ranges: read up to there
      static uint8_t junk[1024];
      uint32_t skip = offset;
      uint32_t ts = millis();
      while (skip && millis() - ts < 30000 && (s->connected() || s->available()) && gen == myGen) {
        int r = s->read(junk, min<uint32_t>(skip, sizeof junk));
        if (r > 0) skip -= r; else delay(2);
      }
      left -= offset;
    }
    if (left <= 0) { http.end(); return; }
    int hl = snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n",
                      ctype, (unsigned long)(left + prefixLen));
    int fd = c.fd();
    if (!sendAll(fd, (const uint8_t *)head, hl, myGen) || !sendAll(fd, prefix, prefixLen, myGen)) { http.end(); return; }
    uint8_t buf[2048];
    uint32_t last = millis();
    while (gen == myGen && (s->connected() || s->available())) {
      int a = s->available();
      if (a <= 0) {
        if (millis() - last > 15000) break;
        vTaskDelay(pdMS_TO_TICKS(3));
        continue;
      }
      int r = s->read(buf, min<int>(a, sizeof buf));
      if (r <= 0) continue;
      last = millis();
      if (!sendAll(fd, buf, r, myGen)) break;
    }
    http.end();
  }
};
static RangeProxy rangeProxy;
#endif

struct Radio {
#if HAS_RADIO
  ::Audio *dec = nullptr;
#endif
  bool available = false;          // PSRAM: the decoder's buffers live there
  volatile uint8_t source = SRC_VERPIXELD;
  volatile bool playing = false;   // a station is chosen and should play (it may be connecting)
  volatile bool connecting = false;
  char station[StNameLen] = "";    // the chosen station's name (or the stream's own when it has none)
  char url[TrackUrlLen] = "";
  char streamTitle[128] = "";      // ICY title: mostly "Artist - Title"
  char codec[12] = "";
  uint32_t bitrate = 0;
  char error[64] = "";
  uint32_t startedAt = 0, retryAt = 0;
  uint8_t retries = 0;
  int favIndex = -1;               // the favorite that plays, -1 another station
  static const int RecentMax = 10;
  Station recent[RecentMax];       // the stations played last, newest first (NVS "radio"/"recent")
  int recentCount = 0;
  volatile uint32_t tunedAt = 0;   // millis() a new station was chosen: the display shows the tuning dial

  // A track from the music library (Music.h) instead of a station: a file that ends. No reconnects, not
  // "the last station"; at its end trackEnd() is called (the next track). station = the album.
  volatile bool music = false;
  volatile bool paused = false;
  volatile bool trackFailed = false;   // the last track ended without a sound (would not play)
  bool trackLive = false, endReported = false;
  uint32_t endedAt = 0;
  char nextTitle[128] = "";
  // Where the track really is when url is only its name ("tidal:<id>"): a long, signed address. PSRAM.
  static const size_t DirectLen = 2048;
  char *direct = nullptr;
  uint32_t trackDur = 0;               // the server's length (s); 0: the decoder's
  uint32_t trackBps = 0;               // a seek: the bitrate found (for the byte, without a length)
  volatile uint32_t posS = 0, durS = 0;
  void (*trackEnd)() = nullptr;
  // Seeking: through the RangeProxy (posBase = the second it started at), or, for a codec it does not
  // know, the decoder runs ahead without a sound until it reaches skipTo (s after posBase; -1 = not).
  volatile int32_t skipTo = -1;
  uint32_t trackFrom = 0;              // where the next track starts (s), resuming
  // Sound decoded since the track began, counted here: the library takes AAC's and OGG's time from the clock,
  // so running ahead to a second took as long as playing it.
  volatile uint32_t decFrames = 0, decRate = 44100;
  uint32_t decodedS() const { return decFrames / decRate; }
#if HAS_RADIO
  static unsigned reopened() { return rangeProxy.reopened; }
#else
  static unsigned reopened() { return 0; }
#endif
  uint8_t trackKind = 0;               // RangeProxy::Kind of the track
  volatile uint32_t decErrors = 0;     // decoding errors since the start
  uint32_t posBase = 0;                // started in the middle (through the RangeProxy): its second
  volatile uint32_t seekTarget = 0;

  Station favs[FavMax];
  int favCount = 0;

  // A list from radio-browser.info, for the menu.
  Station *found = nullptr;        // PSRAM
  volatile int foundCount = 0;
  volatile bool browsing = false;
  char foundTitle[32] = "";
  char foundQuery[96] = "";        // what the list holds (to not fetch it twice)

  SemaphoreHandle_t lock = nullptr;
  QueueHandle_t queue = nullptr;
  enum CmdKind : uint8_t { C_PLAY, C_STOP, C_BROWSE, C_TRACK, C_PAUSE, C_SEEK };
  struct Cmd {
    uint8_t kind;
    char name[StNameLen];
    char url[TrackUrlLen];
  };

  bool isFavorite(const char *u) const {
    for (int i = 0; i < favCount; i++) if (!strcmp(favs[i].url, u)) return true;
    return false;
  }

  // ---- favorites (NVS "radio"/"favs": name TAB url NEWLINE ...) ----

  void loadFavs() {
    favCount = 0;
    Preferences p;
    p.begin("radio", true);
    size_t n = p.getBytesLength("favs");
    String text;
    if (n > 0 && n < 16000) {
      char *buf = (char *)malloc(n + 1);
      if (buf) { p.getBytes("favs", buf, n); buf[n] = 0; text = buf; free(buf); }
    }
    bool saved = p.isKey("favs");
    p.end();
    if (!saved) {
      // To begin with: stations that answered on 03.12.2026 (HTTP, MP3; the library follows redirects).
      static const char *const Seed[][2] = {
        {"Deutschlandfunk", "http://st01.sslstream.dlf.de/dlf/01/128/mp3/stream.mp3"},
        {"NDR 2", "http://icecast.ndr.de/ndr/ndr2/niedersachsen/mp3/128/stream.mp3"},
        {"N-JOY", "http://icecast.ndr.de/ndr/njoy/live/mp3/128/stream.mp3"},
        {"1LIVE", "http://wdr-1live-live.icecast.wdr.de/wdr/1live/live/mp3/128/stream.mp3"},
        {"SWR3", "http://liveradio.swr.de/sw282p3/swr3/play.mp3"},
        {"Radio Bob", "http://streams.radiobob.de/bob-national/mp3-192/streams.radiobob.de/"},
        {"FluxFM", "http://streams.fluxfm.de/live/mp3-128/audio/"},
        {"Radio Paradise", "http://stream.radioparadise.com/mp3-128"}};
      for (auto &s : Seed) addFav(s[0], s[1], false);
      return;
    }
    int start = 0;
    while (start < (int)text.length() && favCount < FavMax) {
      int nl = text.indexOf('\n', start);
      if (nl < 0) nl = text.length();
      String line = text.substring(start, nl);
      start = nl + 1;
      int tab = line.indexOf('\t');
      if (tab <= 0) continue;
      Station &s = favs[favCount++];
      snprintf(s.name, sizeof s.name, "%s", line.substring(0, tab).c_str());
      snprintf(s.url, sizeof s.url, "%s", line.substring(tab + 1).c_str());
    }
  }

  void saveFavs() {
    String text;
    for (int i = 0; i < favCount; i++) { text += favs[i].name; text += '\t'; text += favs[i].url; text += '\n'; }
    Preferences p;
    p.begin("radio", false);
    p.putBytes("favs", text.c_str(), text.length());
    p.end();
  }

  bool addFav(const char *name, const char *u, bool save = true) {
    if (!u[0] || isFavorite(u) || favCount >= FavMax) return false;
    Station &s = favs[favCount++];
    // A tab or a line break in a name would break the saved list.
    snprintf(s.name, sizeof s.name, "%s", name[0] ? name : u);
    for (char *c = s.name; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
    snprintf(s.url, sizeof s.url, "%s", u);
    if (save) saveFavs();
    refreshFavIndex();
    return true;
  }

  void removeFav(int i) {
    if (i < 0 || i >= favCount) return;
    memmove(&favs[i], &favs[i + 1], (favCount - i - 1) * sizeof(Station));
    favCount--;
    saveFavs();
    refreshFavIndex();
  }

  void moveFav(int i, int d) {
    int j = i + d;
    if (i < 0 || j < 0 || i >= favCount || j >= favCount) return;
    Station t = favs[i];
    favs[i] = favs[j];
    favs[j] = t;
    saveFavs();
    refreshFavIndex();
  }

  void refreshFavIndex() {
    favIndex = -1;
    for (int i = 0; i < favCount; i++) if (!strcmp(favs[i].url, url)) favIndex = i;
  }

  // ---- commands (from the menu, the web page, the encoder: any task) ----

  void send(uint8_t kind, const char *name = "", const char *u = "") {
    if (!queue) return;
    Cmd c;
    c.kind = kind;
    snprintf(c.name, sizeof c.name, "%s", name);
    snprintf(c.url, sizeof c.url, "%s", u);
    xQueueSend(queue, &c, 0);
  }
  void play(const char *name, const char *u) {
    if (!available) { toast("Radio needs PSRAM"); return; }
    // At once, so the display and a second click see it (the task connects in a moment).
    source = SRC_RADIO;
    playing = true;
    music = false;
    paused = false;
    send(C_PLAY, name, u);
  }
  /** A track (a file) from the music library; title = "Artist - Title", dur = its length if known. */
  void playTrack(const char *album, const char *u, const char *title, uint32_t dur, uint32_t from = 0,
                 const char *real = "") {
    if (!available) return;
    if (direct) snprintf(direct, DirectLen, "%s", real);
    snprintf(nextTitle, sizeof nextTitle, "%s", title);
    trackDur = dur;
    trackFrom = from;
    source = SRC_RADIO;
    playing = true;
    music = true;
    paused = false;
    send(C_TRACK, album, u);
  }
  /** Pause or go on (a track only; a station would fall behind its stream). */
  void pause() { if (music && playing) send(C_PAUSE); }
  /** A track: on from second s (it plays on if it was paused). */
  void seek(uint32_t s) {
    if (!music || !playing) return;
    if (durS > 3) s = min<uint32_t>(s, durS - 3);
    seekTarget = s;
    send(C_SEEK);
  }
  /** Where the track is, or where it goes while it seeks. */
  uint32_t position() const { return skipTo >= 0 ? posBase + (uint32_t)skipTo : posS; }
  void playFav(int i) { if (i >= 0 && i < favCount) play(favs[i].name, favs[i].url); }
  void stop() { playing = false; send(C_STOP); }
  /** Back to verpixeld: the radio stops, verpixeld's sound plays again. */
  void toVerpixeld() {
    source = SRC_VERPIXELD;
    playing = false;
    send(C_STOP);
  }
  /** The next or previous favorite (encoder press + turn while the radio plays). */
  int stepFav(int d) {
    if (!favCount) return -1;
    int i = favIndex >= 0 ? favIndex : (d > 0 ? -1 : 0);
    int n = ((i + d) % favCount + favCount) % favCount;
    favIndex = n;          // at once: quick turns step on from here, not from the one still connecting
    playFav(n);
    return n;
  }
  /** A list from radio-browser.info: "top" (Germany by clicks) or "tag:<genre>" or "name:<text>". */
  void browse(const char *query, const char *title) {
    if (browsing) return;
    if (!strcmp(query, foundQuery) && foundCount > 0) return;
    snprintf(foundTitle, sizeof foundTitle, "%s", title);
    foundCount = 0;
    browsing = true;
    send(C_BROWSE, title, query);
  }

  // ---- the task ----

  void loadRecent() {
    Preferences p;
    p.begin("radio", true);
    if (p.getBytesLength("recent") == sizeof recent) {
      p.getBytes("recent", recent, sizeof recent);
      recentCount = p.getUChar("recentN", 0);
      recentCount = constrain(recentCount, 0, RecentMax);
    }
    p.end();
  }
  void pushRecent(const char *name, const char *u) {
    int at = recentCount;
    for (int i = 0; i < recentCount; i++) if (!strcmp(recent[i].url, u)) at = i;
    if (at == 0 && recentCount) return;                 // already on top: no flash write
    if (at == recentCount) at = min(recentCount, RecentMax - 1); else recentCount--;
    memmove(&recent[1], &recent[0], at * sizeof(Station));
    snprintf(recent[0].name, StNameLen, "%s", name);
    snprintf(recent[0].url, StUrlLen, "%s", u);
    recentCount = min(recentCount + 1, RecentMax);
    Preferences p;
    p.begin("radio", false);
    p.putBytes("recent", recent, sizeof recent);
    p.putUChar("recentN", recentCount);
    p.end();
  }

  void begin() {
    loadFavs();
    loadRecent();
    available = HAS_RADIO && psramFound();
    if (!available) return;
    found = (Station *)ps_malloc(sizeof(Station) * FoundMax);
    direct = (char *)heap_caps_calloc(1, DirectLen, MALLOC_CAP_SPIRAM);
    queue = xQueueCreate(6, sizeof(Cmd));
    // 12 KB: HTTPS (mbedTLS) runs in here when a station is on https.
    // The network side (HTTP, TLS) on CPU 0 with Wi-Fi; the decoder runs on CPU 1 (run()).
    xTaskCreatePinnedToCore(task, "radio", 12288, this, 2, nullptr, 0);
  }

#if HAS_RADIO
  static void task(void *arg) { ((Radio *)arg)->run(); }
  inline static ::Audio *roomIn = nullptr;

  void run() {
    // The decoder's I2S on port 1, without pins: nothing reaches it (audio_process_i2s takes every block).
    dec = new ::Audio(I2S_NUM_1);
    // setPinout() moves the decoder's buffers to PSRAM; the pins (255 = none) are refused, as wanted.
    dec->setPinout(255, 255, 255, -1);
    dec->setBufsize(-1, 600 * 1024);     // ~40 s of 128 kbit/s in PSRAM: rides out Wi-Fi gaps
    dec->setVolumeSteps(21);
    dec->setVolume(21);                  // full; the player sets the volume
    dec->setConnectionTimeout(4000, 8000);
    // The decoder on CPU 1, away from Wi-Fi and lwIP on CPU 0: HE-AAC (AAC+) next to Wi-Fi kept CPU 0 so busy
    // that its idle task starved and the task watchdog restarted the board (03.12.).
    dec->setAudioTaskCore(1);
    rangeProxy.room = [] { return roomIn->inBufferFree() > 16000; };
    roomIn = dec;
    for (;;) {
      Cmd c;
      if (xQueueReceive(queue, &c, 0) == pdTRUE) handle(c);
      if (dec->isRunning()) dec->loop();
      watch();
      if (dec->isRunning()) {
        snprintf(codec, sizeof codec, "%s", dec->getCodecname());
        bitrate = dec->getBitRate() / 1000;
        if (music && !(skipTo >= 0 && decodedS() == 0)) {
          posS = posBase + decodedS();
          // The server's length if it gave one (the decoder's guess wanders, and through the RangeProxy it
          // sees only the rest).
          uint32_t d = dec->getAudioFileDuration();
          if (d && !trackDur) durS = posBase + d;
        }
      }
      vTaskDelay(pdMS_TO_TICKS(dec->isRunning() ? 2 : 20));
    }
  }

  void handle(const Cmd &c) {
    switch (c.kind) {
      case C_PLAY: connect(c.name, c.url); break;
      case C_STOP: halt(); break;
      case C_BROWSE: fetchList(c.url); browsing = false; if (g_vfdTask) xTaskNotifyGive(g_vfdTask); break;
      case C_TRACK: connect(c.name, c.url, true); break;
      case C_PAUSE:
        if (music && playing && (dec->isRunning() || paused) && dec->pauseResume()) paused = !paused;
        break;
      case C_SEEK: {
        if (!music || !playing) break;
        uint32_t s = seekTarget;
        bool direct = trackKind != RangeProxy::K_NONE || RangeProxy::kindOf(url, codec) != RangeProxy::K_NONE;
        if (!direct && paused && dec->pauseResume()) paused = false;
        if (!direct && dec->isRunning() && s >= posBase + decodedS()) {
          skipTo = s - posBase;             // ahead: the decoder runs there
        } else {
          // Back (or it had ended): from the start, running ahead to s.
          char n[StNameLen], u[TrackUrlLen];
          snprintf(n, sizeof n, "%s", station);
          snprintf(u, sizeof u, "%s", url);
          snprintf(nextTitle, sizeof nextTitle, "%s", streamTitle);
          trackDur = durS;
          trackFrom = s;
          trackBps = bitrate * 1000;
          connect(n, u, true);
        }
        Serial.printf("[radio] seek to %lu s\n", (unsigned long)s);
        break;
      }
    }
  }

  void halt() {
    audio.pushAbort = true;
    dec->stopSong();
    audio.pushAbort = false;
    connecting = false;
    paused = false;
    skipTo = -1;
    streamTitle[0] = 0;
    codec[0] = 0;
    bitrate = 0;
    if (source == SRC_VERPIXELD) audio.switchSource(false, SampleRate);
  }

  void connect(const char *name, const char *u, bool track = false) {
    const char *via = nullptr;   // where the decoder gets it (the RangeProxy), if not from url
    const bool named = track && direct && direct[0];   // url is the name only, direct the address
    uint8_t kind = RangeProxy::kindOf(named ? direct : u, !strcmp(u, url) ? codec : "");   // before codec is cleared
    if (kind == RangeProxy::K_NONE && track) kind = !strcmp(u, url) ? trackKind : named ? (uint8_t)RangeProxy::K_M4A : kind;
    trackKind = track ? kind : (uint8_t)RangeProxy::K_NONE;
    if (!track && (strcmp(u, url) != 0 || !audio.live)) tunedAt = millis();   // a new station (not a reconnect)
    audio.pushAbort = true;
    dec->stopSong();
    audio.pushAbort = false;
    snprintf(station, sizeof station, "%s", name[0] ? name : u);
    snprintf(url, sizeof url, "%s", u);
    streamTitle[0] = 0;
    codec[0] = 0;
    error[0] = 0;
    bitrate = 0;
    refreshFavIndex();
    source = SRC_RADIO;
    playing = true;
    connecting = true;
    paused = false;
    startedAt = millis();
    audio.switchSource(true, 44100);
    music = track;
    if (track) {
      snprintf(streamTitle, sizeof streamTitle, "%s", nextTitle);
      trackLive = endReported = false;
      trackFailed = false;
      endedAt = 0;
      posS = trackFrom;
      durS = trackDur;
      posBase = 0;
      skipTo = -1;
      if (trackFrom > 0 || kind == RangeProxy::K_M4A) {
        // M4A always (see RangeProxy). In the middle: through the RangeProxy, else the decoder runs there from the start.
        via = rangeProxy.prepare(named ? direct : url, kind, trackFrom, trackDur, trackBps);
        if (via) posBase = trackFrom;
        else {
          if (trackFrom > 0) skipTo = trackFrom;
          Serial.printf("[radio] not through the proxy (%s)\n", rangeProxy.why);
        }
      }
      trackFrom = 0;
      trackBps = 0;
    } else {
      skipTo = -1;
      posBase = 0;
      saveLast();
      pushRecent(station, url);
    }
    Serial.printf("[radio] %s %s\n", station, url);
    decFrames = 0;
    bool ok = false;
    // A track is not asked for again later, as a station is: some servers drop a connection at once.
    for (int i = 0; i < (track ? 6 : 1) && !ok; i++) {
      if (i) delay(300);
      ok = dec->connecttohost(via ? via : named ? direct : url);
    }
    if (!ok) {
      snprintf(error, sizeof error, "cannot connect");
      connecting = false;
      retryAt = millis() + 5000;
    }
  }

  /** A track: when the decoder is done and the ring has played out, the next one (Music). */
  void trackWatch(uint32_t now) {
    if (paused || endReported) return;
    if (dec->isRunning()) { if (audio.live) trackLive = true; endedAt = 0; return; }
    if (!endedAt) endedAt = now;
    if (audio.w - audio.r > 1024 && now - endedAt < 4000) return;   // its last second still playing
    trackFailed = !trackLive;
    endReported = true;
    Serial.printf("[radio] track %s\n", trackFailed ? "would not play" : "ended");
    if (trackEnd) trackEnd();
  }

  /** Reconnects a station that should play but stopped (stream ended, Wi-Fi gone): after 5 s, then slower. */
  void watch() {
    uint32_t now = millis();
    if (connecting && audio.live) { connecting = false; retries = 0; }
    if (!playing || source != SRC_RADIO) return;
    if (music) { trackWatch(now); return; }
    if (dec->isRunning()) {
      // Connected but no sound for 15 s: try again.
      if (!audio.live && now - startedAt > 15000 && now - audio.lastPacket > 15000) {
        snprintf(error, sizeof error, "no sound");
        retryAt = now;
        dec->stopSong();
      }
      // The decoder cannot keep up (an underrun every few seconds for half a minute, with the data there):
      // stop rather than stutter (and load the CPU for nothing).
      static uint32_t winAt = 0, winUnder = 0;
      // Not in the first 20 s: a stream starts with a few underruns while the decoder finds its feet.
      if (now - startedAt < 20000 || now - winAt > 30000) { winAt = now; winUnder = audio.underruns; }
      else if (audio.underruns - winUnder > 8 && now - startedAt > 20000 && dec->inBufferFilled() > 16000) {
        snprintf(error, sizeof error, "station too heavy");
        Serial.printf("[radio] %s: decoder too slow, stopped\n", station);
        playing = false;
        audio.pushAbort = true;
        dec->stopSong();
        audio.pushAbort = false;
        winAt = 0;
      }
      return;
    }
    if (!retryAt) retryAt = now + 3000;
    if ((int32_t)(now - retryAt) < 0) return;
    if (WiFi.status() != WL_CONNECTED) { retryAt = now + 2000; return; }
    retries = min<uint8_t>(retries + 1, 6);
    retryAt = 0;
    Serial.printf("[radio] reconnect %u\n", retries);
    char n[StNameLen], u[TrackUrlLen];
    snprintf(n, sizeof n, "%s", station);
    snprintf(u, sizeof u, "%s", url);
    connect(n, u);
    retryAt = millis() + 5000u * retries;
  }
#else
  static void task(void *) { vTaskDelete(nullptr); }   // never started: available is false
#endif

  // The station that played last, for the start (NVS, written when a station is chosen).
  void saveLast() {
    Preferences p;
    p.begin("radio", false);
    p.putString("lastName", station);
    p.putString("lastUrl", url);
    p.putUChar("src", source);
    p.end();
  }
  void saveSource() {
    Preferences p;
    p.begin("radio", false);
    p.putUChar("src", source);
    p.end();
  }
  /**
   * From loop(): whether a station plays, to NVS once it has been so for 2 s (stepping through favorites
   * writes nothing). Not while an update stops the radio: it plays again after that.
   */
  void noteOn() {
    static int8_t saved = -1;
    static uint32_t since = 0;
    if (!available || g_updateAt) { since = 0; return; }
    bool on = playing && !music && source == SRC_RADIO;
    if (saved == (on ? 1 : 0)) { since = 0; return; }
    if (!since) { since = millis() | 1; return; }
    if (millis() - since < 2000) return;
    Preferences p;
    p.begin("radio", false);
    if (p.getUChar("on", 255) != (on ? 1 : 0)) p.putUChar("on", on ? 1 : 0);
    p.end();
    saved = on ? 1 : 0;
    since = 0;
  }
  /** The station that played last (not a track), e.g. for the alarm. false: none. */
  bool playLastStation() {
    if (url[0] && !music) { play(station, url); return true; }
    Preferences p;
    p.begin("radio", true);
    String n = p.getString("lastName", ""), u = p.getString("lastUrl", "");
    p.end();
    if (!u.length()) return false;
    play(n.c_str(), u.c_str());
    return true;
  }
  /** After a start: the radio again if it played when the board went off. */
  void resume() {
    if (!available) return;
    Preferences p;
    p.begin("radio", true);
    uint8_t src = p.getUChar("src", SRC_VERPIXELD);
    String n = p.getString("lastName", ""), u = p.getString("lastUrl", "");
    bool on = p.getUChar("on", 1) != 0;
    p.end();
    if (src != SRC_RADIO || !u.length()) return;
    // After a crash or a watchdog the station may be the cause: keep it chosen but stopped, or a station
    // that breaks the decoder would restart the board for ever.
    esp_reset_reason_t why = esp_reset_reason();
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    if (crashed || !on) {                  // stopped before: chosen, but silent
      source = SRC_RADIO;
      playing = false;
      snprintf(station, sizeof station, "%s", n.c_str());
      snprintf(url, sizeof url, "%s", u.c_str());
      refreshFavIndex();
      if (crashed && on) snprintf(error, sizeof error, "stopped after a %s", resetReason());
      audio.switchSource(true, 44100);
      return;
    }
    play(n.c_str(), u.c_str());
  }

  // ---- radio-browser.info ----

  void fetchList(const char *query) {
    char path[220];
    String q = query;
    if (q == "top")
      snprintf(path, sizeof path, "/json/stations/search?countrycode=DE&order=clickcount&reverse=true&limit=%d&hidebroken=true", FoundMax);
    else if (q.startsWith("tag:"))
      snprintf(path, sizeof path, "/json/stations/search?tag=%s&tagExact=true&order=clickcount&reverse=true&limit=%d&hidebroken=true",
               urlEncode(q.substring(4)).c_str(), FoundMax);
    else
      snprintf(path, sizeof path, "/json/stations/search?name=%s&order=clickcount&reverse=true&limit=%d&hidebroken=true",
               urlEncode(q.startsWith("name:") ? q.substring(5) : q).c_str(), FoundMax);
    // Plain HTTP: the list is public, and TLS would want 40 KB more while a station plays.
    static const char *const Hosts[] = {"de1.api.radio-browser.info", "de2.api.radio-browser.info", "all.api.radio-browser.info"};
    int n = -1;
    for (const char *h : Hosts) {
      n = fetchFrom(h, path);
      if (n >= 0) break;
    }
    foundCount = max(0, n);
    snprintf(foundQuery, sizeof foundQuery, "%s", n > 0 ? query : "");
    Serial.printf("[radio] %s: %d stations\n", query, n);
  }

  int fetchFrom(const char *hostName, const char *path) {
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(6000);
    http.setConnectTimeout(4000);
    http.setUserAgent("phosphor/" FW_VERSION);
    http.useHTTP10(true);                // no chunked answer: the JSON parser reads the stream as it is
    if (!http.begin(client, hostName, 80, path)) return -1;
    int code = http.GET();
    if (code != 200) { Serial.printf("[radio] %s: HTTP %d\n", hostName, code); http.end(); return -1; }
    JsonDocument filter;
    filter[0]["name"] = true;
    filter[0]["url_resolved"] = true;
    filter[0]["codec"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) { Serial.printf("[radio] %s: %s\n", hostName, err.c_str()); return -1; }
    int n = 0;
    for (JsonObject s : doc.as<JsonArray>()) {
      if (n >= FoundMax) break;
      const char *u = s["url_resolved"] | "";
      const char *c = s["codec"] | "";
      // The decoder knows MP3, AAC, FLAC, Opus and Vorbis; skip the rest and URLs that do not fit.
      if (!u[0] || strlen(u) >= StUrlLen) continue;
      if (c[0] && !strcasestr(c, "mp3") && !strcasestr(c, "aac") && !strcasestr(c, "flac") && !strcasestr(c, "ogg") &&
          !strcasestr(c, "opus") && !strcasestr(c, "vorbis")) continue;
      snprintf(found[n].name, StNameLen, "%s", trimmed(s["name"] | "?").c_str());
      snprintf(found[n].url, StUrlLen, "%s", u);
      n++;
    }
    return n;
  }

  static String trimmed(const char *s) { String t = s; t.trim(); return t; }

  static String urlEncode(const String &s) {
    String o;
    for (char c : s) {
      if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') o += c;
      else { char b[4]; snprintf(b, sizeof b, "%%%02X", (uint8_t)c); o += b; }
    }
    return o;
  }

  /** Name and ICY title as one line for the display: "Artist - Title · Station". */
  void titleLine(char *out, size_t n) {
    if (streamTitle[0] && strcmp(streamTitle, station) != 0)
      snprintf(out, n, "%s \xC2\xB7 %s", streamTitle, station);
    else
      snprintf(out, n, "%s", station);
  }
};
static Radio radio;

#if HAS_RADIO
// ---- the library's callbacks (from its tasks) ----

void audio_process_i2s(int16_t *outBuff, uint16_t validSamples, uint8_t bitsPerSample, uint8_t channels, bool *continueI2S) {
  *continueI2S = false;                     // never to the library's own I2S
  // The library runs its decoder at priority 2, as the display and the main loop on this core: an animation and the
  // web page at once left it a third of the time, and the sound had gaps. It sleeps whenever the ring is full.
  static bool raised = false;
  if (!raised) { raised = true; vTaskPrioritySet(nullptr, 3); }
  if (radio.source != SRC_RADIO || !radio.playing) return;
  uint32_t sr = radio.dec ? radio.dec->getSampleRate() : 44100;
  if (sr >= 8000) radio.decRate = sr;
  radio.decFrames = radio.decFrames + validSamples;
  // Seeking: no sound until the decoder is where it should be.
  if (radio.skipTo >= 0) {
    if (radio.decodedS() < (uint32_t)radio.skipTo) return;
    radio.skipTo = -1;
  }
  if (sr >= 8000 && sr != audio.wantRate) audio.switchSource(true, sr);
  audio.pushFrames(outBuff, validSamples);   // stereo s16 (the library makes mono stereo)
}

void audio_showstreamtitle(const char *info) {
  snprintf(radio.streamTitle, sizeof radio.streamTitle, "%s", info);
  songs.add(info, radio.station);
  Serial.printf("[radio] title %s\n", info);
}

void audio_showstation(const char *info) {
  // The stream's own name only when the station came without one (a URL).
  if (info && info[0] && !strncmp(radio.station, "http", 4)) snprintf(radio.station, sizeof radio.station, "%s", info);
}

void audio_info(const char *info) {
  if (strstr(info, "decode error")) radio.decErrors = radio.decErrors + 1;
  if (strstr(info, "rror") || strstr(info, "failed") || strstr(info, "timeout")) {
    snprintf(radio.error, sizeof radio.error, "%s", info);
    Serial.printf("[radio] %s\n", info);
  }
}

void audio_eof_stream(const char *info) { Serial.printf("[radio] stream ended %s\n", info); }
#endif
