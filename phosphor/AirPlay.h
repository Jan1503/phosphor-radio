// AirPlay 1 (RAOP, as AirPort Express and shairport): iPhone, iPad and Mac play straight to the board.
//
//   mDNS:     "_raop._tcp" as "<MAC>@<name>", RTSP on port 5002, TXT as shairport-sync's classic mode
//             (ALAC or PCM, RSA key exchange, no password, text and progress metadata).
//   RTSP:     OPTIONS (Apple-Challenge answered with the AirPort key), ANNOUNCE (SDP: codec, AES key and
//             IV), SETUP (UDP ports), RECORD, FLUSH (pause, seek), SET_PARAMETER (volume, title, progress),
//             GET_PARAMETER, TEARDOWN. One sender at a time; a new one takes over.
//   Audio:    RTP over UDP (port 6000), AES-128-CBC per packet, ALAC frames of 352 samples, 44.1 kHz. A
//             jitter buffer of 512 packets (4 s, PSRAM) sorts them by sequence; lost packets are asked for
//             again on the control port (6001). Playback starts at 1.75 s of buffer, so with the player's
//             ring (0.25 s) the sound comes about 2 s after it was sent, what the sender assumes: video on
//             the phone stays in step. The buffer is held there by dropping or repeating single samples.
//   Remote:   the knob works the phone over DACP (play/pause, next, previous, volume), found by mDNS.
//
// The key is the AirPort Express key that every open AirPlay 1 receiver carries (shairport, shairport-sync,
// squeezelite); the ALAC decoder is David Hammerton's (alac.c, MIT licence), as in shairport-sync.
#pragma once

#if HAS_RADIO
#include <lwip/sockets.h>
#include <mdns.h>
#include <esp_random.h>
#include <esp_rom_crc.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <mbedtls/aes.h>
#include <mbedtls/base64.h>
extern "C" {
#include "alac.h"
}

static const char AirPortKey[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "MIIEpQIBAAKCAQEA59dE8qLieItsH1WgjrcFRKj6eUWqi+bGLOX1HL3U3GhC/j0Qg90u3sG/1CUt\n"
    "wC5vOYvfDmFI6oSFXi5ELabWJmT2dKHzBJKa3k9ok+8t9ucRqMd6DZHJ2YCCLlDRKSKv6kDqnw4U\n"
    "wPdpOMXziC/AMj3Z/lUVX1G7WSHCAWKf1zNS1eLvqr+boEjXuBOitnZ/bDzPHrTOZz0Dew0uowxf\n"
    "/+sG+NCK3eQJVxqcaJ/vEHKIVd2M+5qL71yJQ+87X6oV3eaYvt3zWZYD6z5vYTcrtij2VZ9Zmni/\n"
    "UAaHqn9JdsBWLUEpVviYnhimNVvYFZeCXg/IdTQ+x4IRdiXNv5hEewIDAQABAoIBAQDl8Axy9XfW\n"
    "BLmkzkEiqoSwF0PsmVrPzH9KsnwLGH+QZlvjWd8SWYGN7u1507HvhF5N3drJoVU3O14nDY4TFQAa\n"
    "LlJ9VM35AApXaLyY1ERrN7u9ALKd2LUwYhM7Km539O4yUFYikE2nIPscEsA5ltpxOgUGCY7b7ez5\n"
    "NtD6nL1ZKauw7aNXmVAvmJTcuPxWmoktF3gDJKK2wxZuNGcJE0uFQEG4Z3BrWP7yoNuSK3dii2jm\n"
    "lpPHr0O/KnPQtzI3eguhe0TwUem/eYSdyzMyVx/YpwkzwtYL3sR5k0o9rKQLtvLzfAqdBxBurciz\n"
    "aaA/L0HIgAmOit1GJA2saMxTVPNhAoGBAPfgv1oeZxgxmotiCcMXFEQEWflzhWYTsXrhUIuz5jFu\n"
    "a39GLS99ZEErhLdrwj8rDDViRVJ5skOp9zFvlYAHs0xh92ji1E7V/ysnKBfsMrPkk5KSKPrnjndM\n"
    "oPdevWnVkgJ5jxFuNgxkOLMuG9i53B4yMvDTCRiIPMQ++N2iLDaRAoGBAO9v//mU8eVkQaoANf0Z\n"
    "oMjW8CN4xwWA2cSEIHkd9AfFkftuv8oyLDCG3ZAf0vrhrrtkrfa7ef+AUb69DNggq4mHQAYBp7L+\n"
    "k5DKzJrKuO0r+R0YbY9pZD1+/g9dVt91d6LQNepUE/yY2PP5CNoFmjedpLHMOPFdVgqDzDFxU8hL\n"
    "AoGBANDrr7xAJbqBjHVwIzQ4To9pb4BNeqDndk5Qe7fT3+/H1njGaC0/rXE0Qb7q5ySgnsCb3DvA\n"
    "cJyRM9SJ7OKlGt0FMSdJD5KG0XPIpAVNwgpXXH5MDJg09KHeh0kXo+QA6viFBi21y340NonnEfdf\n"
    "54PX4ZGS/Xac1UK+pLkBB+zRAoGAf0AY3H3qKS2lMEI4bzEFoHeK3G895pDaK3TFBVmD7fV0Zhov\n"
    "17fegFPMwOII8MisYm9ZfT2Z0s5Ro3s5rkt+nvLAdfC/PYPKzTLalpGSwomSNYJcB9HNMlmhkGzc\n"
    "1JnLYT4iyUyx6pcZBmCd8bD0iwY/FzcgNDaUmbX9+XDvRA0CgYEAkE7pIPlE71qvfJQgoA9em0gI\n"
    "LAuE4Pu13aKiJnfft7hIjbK+5kyb3TysZvoyDnb3HOKvInK7vXbKuU4ISgxB2bB3HcYzQMGsz1qJ\n"
    "2gG0N5hvJpzwwhbhXqFKA4zaaSrw622wDniAK5MlIE0tIAKKP4yxNGjoD2QYjhBGuhvkWKY=\n"
    "-----END RSA PRIVATE KEY-----\n";

static int apRng(void *, unsigned char *out, size_t n) {
  esp_fill_random(out, n);
  return 0;
}
#endif

static const int ApFrames = 352;                 // samples per packet
static const int ApSlots = 512;                  // jitter buffer: 4 s
static const int ApTarget = 190;                 // packets in the buffer while it plays (1.52 s) ...
static const int ApStart = 190;                  // ... and before it starts; + the ring's 0.25 s = ~1.8 s
static const uint16_t ApPortRtsp = 5002, ApPortAudio = 6000, ApPortControl = 6001, ApPortTiming = 6002;

struct ApSlot {
  volatile int32_t seq;                          // extended sequence number, -1 = empty
  uint16_t frames;
  int16_t pcm[ApFrames * 2];
};

struct AirPlay {
  bool available = false;
  volatile bool active = false;                  // a sender plays (RECORD .. TEARDOWN)
  volatile bool streaming = false;               // sound comes now
  volatile bool kick = false;                    // drop the sender (another source was chosen)
  char client[48] = "";                          // the sender's name ("Jan's iPhone")
  char title[96] = "", artist[96] = "", album[96] = "";
  // progress: RTP times of start, now and end (from SET_PARAMETER), and when it came
  volatile uint32_t progStart = 0, progNow = 0, progEnd = 0, progAt = 0;
  volatile bool paused = false;                  // FLUSH without new sound
  volatile bool parked = false;                  // paused and let go by the phone, see below
  // statistics
  volatile uint32_t packets = 0, resent = 0, asked = 0, lost = 0, late = 0, badFrames = 0, drift = 0;
  volatile uint32_t pcmSum = 0;                  // sum of the CRC-32 of every decoded packet (a test checks it)

#if HAS_RADIO
  ApSlot *slots = nullptr;
  SemaphoreHandle_t slotLock = nullptr;
  volatile int32_t highest = -1;                 // the newest packet's extended sequence number
  volatile int32_t playSeq = -1;                 // the next one to play
  volatile bool flushReq = false;
  // Paused and let go: the iPhone ends the session (TEARDOWN) some seconds after a pause. The board stays on
  // AirPlay with the song shown, so a click can start the phone again (it then connects anew).
  uint32_t parkedUntil = 0;
  // Paused from the knob: the iPhone keeps sending (silence) after a DACP pause and ends the session
  // ~7 s later (TEARDOWN); its packets must not lift the pause. Only the knob's play (or a new session) does.
  volatile bool knobPause = false;
  volatile int32_t flushSeq = -1;                // after a FLUSH: packets before this one are old
  volatile uint32_t lastPacketAt = 0;

  int lsock = -1, csock = -1, audioSock = -1, ctrlSock = -1, timeSock = -1;
  uint32_t clientIp = 0;                         // network order
  uint16_t remoteCtrl = 0, remoteTiming = 0;
  bool encrypted = false, l16 = false;
  mbedtls_aes_context aes;
  uint8_t aesIv[16];
  alac_file *alac = nullptr;
  mbedtls_pk_context pk;
  bool pkOk = false;
  uint8_t mac[6];
  uint8_t prevSource = 0;
  bool prevRadio = false;
  bool announced = false;

  // DACP: the phone's remote control service
  char dacpId[24] = "", activeRemote[24] = "";
  uint16_t dacpPort = 0;
  char dacpCmd[64] = "";
  volatile bool dacpPending = false;

  // RTSP input
  char *rbuf = nullptr;
  static const int RBufSize = 16384;
  int rlen = 0;
  int discard = 0;                               // body bytes still to skip (too big to keep)
  uint8_t *imgBuf = nullptr;                     // artwork bigger than rbuf, gathered in PSRAM
  int imgLen = 0, imgHave = 0;
#endif

  void begin() {
#if HAS_RADIO
    if (!psramFound()) return;
    slots = (ApSlot *)heap_caps_calloc(ApSlots, sizeof(ApSlot), MALLOC_CAP_SPIRAM);
    rbuf = (char *)heap_caps_malloc(RBufSize, MALLOC_CAP_SPIRAM);
    if (!slots || !rbuf) { Serial.println("[airplay] no memory"); return; }
    for (int i = 0; i < ApSlots; i++) slots[i].seq = -1;
    slotLock = xSemaphoreCreateMutex();
    mbedtls_aes_init(&aes);
    mbedtls_pk_init(&pk);
    pkOk = mbedtls_pk_parse_key(&pk, (const unsigned char *)AirPortKey, sizeof AirPortKey, nullptr, 0, apRng,
                                nullptr) == 0;
    if (!pkOk) Serial.println("[airplay] key not read");
    WiFi.macAddress(mac);
    available = true;
    // Network (RTSP, UDP, decrypt, decode) on CPU 0 with Wi-Fi; RSA needs a deep stack.
    xTaskCreatePinnedToCore(netTask, "airplay", 12288, this, 2, nullptr, 0);
    // Playout on CPU 1, next to the player.
    xTaskCreatePinnedToCore(playTask, "apPlay", 6144, this, 3, nullptr, 1);
#endif
  }

  /** The name the phone shows. */
  static void serviceName(char *out, size_t n) {
    snprintf(out, n, "%s", cfg.name.length() ? cfg.name.c_str() : g_hostname);
  }

  /** "_raop._tcp": called from Net once mDNS runs. */
  void announce() {
#if HAS_RADIO
    if (!available || announced) return;
    char name[64], inst[96];
    serviceName(name, sizeof name);
    snprintf(inst, sizeof inst, "%02X%02X%02X%02X%02X%02X@%s", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], name);
    static mdns_txt_item_t txt[] = {
        {"txtvers", "1"}, {"ch", "2"},        {"cn", "0,1"},   {"et", "0,1"},  {"ek", "1"},
        {"sv", "false"},  {"da", "true"},     {"sr", "44100"}, {"ss", "16"},   {"pw", "false"},
        {"vn", "65537"},  {"tp", "UDP"},      {"md", "0,1,2"},   {"vs", "105.1"}, {"sm", "false"},
        {"sf", "0x4"},    {"am", "verpixeld"}};
    esp_err_t e = mdns_service_add(inst, "_raop", "_tcp", ApPortRtsp, txt, sizeof txt / sizeof txt[0]);
    announced = e == ESP_OK;
    Serial.printf("[airplay] %s %s\n", inst, announced ? "announced" : "not announced");
#endif
  }

  /** Position and length of the song in ms (0 = unknown). */
  uint32_t positionMs() const {
    if (!progAt || progEnd <= progStart) return 0;
    uint32_t p = (uint32_t)((uint64_t)(progNow - progStart) * 1000 / 44100);
    if (streaming && !paused) p += millis() - progAt;
    return min(p, lengthMs());
  }
  uint32_t lengthMs() const {
    return progEnd > progStart ? (uint32_t)((uint64_t)(progEnd - progStart) * 1000 / 44100) : 0;
  }

  /** "Artist - Title · Album" for the display's title lines. */
  void titleLine(char *t, size_t n) const {
    const char *who = client[0] ? client : "AirPlay";
    if (title[0] && artist[0]) snprintf(t, n, "%s - %s \xC2\xB7 %s", artist, title, album[0] ? album : who);
    else if (title[0]) snprintf(t, n, "%s \xC2\xB7 %s", title, album[0] ? album : who);
    else snprintf(t, n, "AirPlay \xC2\xB7 %s", who);
  }

  /** The phone gave a remote (DACP-ID): the knob can work it. */
  bool canRemote() const {
#if HAS_RADIO
    return dacpId[0] != 0;
#else
    return false;
#endif
  }

  /** The knob on the phone (DACP): "playpause", "nextitem", "previtem" or a volume. */
  void remote(const char *cmd) {
#if HAS_RADIO
    if ((!active && !parked) || !dacpId[0]) return;
    if (!strcmp(cmd, "playpause") && active) {
      if (!paused) {
        // Pause here at once: the phone's own stop reaches the speaker only ~2 s later (its buffer).
        if (progAt) {
          progNow += (uint32_t)((uint64_t)(millis() - progAt) * 441 / 10);
          progAt = millis();
        }
        paused = true;
        knobPause = true;
        log("knob: pause");
        flushReq = true;
      } else {
        // Play: take the phone's sound again from the next packet on.
        knobPause = false;
        log("knob: play");
        flushReq = true;
      }
      if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
    }
    if (parked) log("knob: %s while parked", cmd);
    snprintf(dacpCmd, sizeof dacpCmd, "%s", cmd);
    dacpPending = true;
#endif
  }
  void remoteVolume(int v) {
    char c[64];
    float db = v <= 0 ? -144.0f : -30.0f + 30.0f * v / 100.0f;
    snprintf(c, sizeof c, "setproperty?dmcp.device-volume=%.6f", db);
    remote(c);
  }

#if HAS_RADIO
  // ------------------------------------------------------------------------------------ source switch

  void claimSource() {
    prevSource = radio.source;
    prevRadio = radio.source == SRC_RADIO && radio.playing;
    radio.source = SRC_AIRPLAY;
    if (prevRadio) radio.stop();
    audio.switchSource(true, 44100);
    g_standby = false;                           // a phone that plays wakes the board
  }

  void releaseSource() {
    if (radio.source != SRC_AIRPLAY) return;     // someone chose another source already
    radio.source = prevSource;
    if (prevSource == SRC_RADIO && prevRadio && radio.url[0] && radio.music)
      radio.playTrack(radio.station, radio.url, radio.streamTitle, radio.durS, radio.posS);   // on where it was
    else if (prevSource == SRC_RADIO && prevRadio && radio.url[0]) radio.play(radio.station, radio.url);
    else if (prevSource == SRC_RADIO) audio.switchSource(true, 44100);
    else audio.switchSource(false, SampleRate);
  }

  void resetBuffer() {
    xSemaphoreTake(slotLock, portMAX_DELAY);
    for (int i = 0; i < ApSlots; i++) slots[i].seq = -1;
    highest = -1;
    playSeq = -1;
    xSemaphoreGive(slotLock);
  }

  void startStream() {
    if (!active) {
      active = true;
      packets = resent = asked = lost = late = badFrames = drift = pcmSum = 0;
      knobPause = false;
      if (parked && radio.source == SRC_AIRPLAY) {   // back after a pause: the source is ours already
        audio.switchSource(true, 44100);
        g_standby = false;
      } else {
        claimSource();
      }
      parked = false;
      log("%s plays", client[0] ? client : "a sender");
      if (!parked) pictures.clearCover();
      // Look up the phone's remote now, so the knob works at the first click.
      if (dacpId[0] && !dacpPort) { dacpCmd[0] = 0; dacpPending = true; }
    }
    paused = false;
    // The 30 s silence check counts from here: the last session's time sent every new phone away at once.
    lastPacketAt = millis();
    resetBuffer();
    flushReq = true;
    if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
  }

  /** park: the phone ended the session while paused; keep the source and the song for a click on play. */
  void endStream(bool park = false) {
    if (!active) return;
    active = false;
    streaming = false;
    resetBuffer();
    if (park && radio.source == SRC_AIRPLAY) {
      parked = true;
      parkedUntil = millis() + 3 * 60000u;   // then back to verpixeld or the radio
      log("paused, waiting for play");
      if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
      return;
    }
    releaseSource();
    title[0] = artist[0] = album[0] = 0;
    progAt = 0;
    dacpPort = 0;
    parked = false;
    pictures.clearCover();
    log("ended");
    if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
  }

  // ------------------------------------------------------------------------------------ helpers

  static int b64dec(const char *in, uint8_t *out, size_t cap) {
    char tmp[600];
    size_t n = 0;
    for (const char *p = in; *p && n < sizeof tmp - 4; p++)
      if (*p != '\r' && *p != '\n' && *p != ' ') tmp[n++] = *p;
    while (n % 4) tmp[n++] = '=';
    size_t olen = 0;
    if (mbedtls_base64_decode(out, cap, &olen, (const unsigned char *)tmp, n) != 0) return -1;
    return (int)olen;
  }

  /** A header's value from the request block (case does not matter), "" if missing. */
  static bool header(const char *hdrs, const char *name, char *out, size_t n) {
    size_t nl = strlen(name);
    for (const char *p = hdrs; p && *p;) {
      const char *eol = strstr(p, "\r\n");
      if (!eol) break;
      if ((size_t)(eol - p) > nl && strncasecmp(p, name, nl) == 0 && p[nl] == ':') {
        const char *v = p + nl + 1;
        while (*v == ' ') v++;
        size_t len = min((size_t)(eol - v), n - 1);
        memcpy(out, v, len);
        out[len] = 0;
        return true;
      }
      p = eol + 2;
    }
    out[0] = 0;
    return false;
  }

  static bool sdpLine(const char *sdp, const char *key, char *out, size_t n) {
    const char *p = strstr(sdp, key);
    if (!p) { out[0] = 0; return false; }
    p += strlen(key);
    size_t len = strcspn(p, "\r\n");
    len = min(len, n - 1);
    memcpy(out, p, len);
    out[len] = 0;
    return true;
  }

  void sendAll(const char *d, size_t n) {
    while (n && csock >= 0) {
      int k = send(csock, d, n, 0);
      if (k <= 0) return;
      d += k;
      n -= k;
    }
  }

  // ---- a short log of what senders did, for /airplaylog (and Serial) ----
  static const int LogLines = 48;
  char logBuf[LogLines][96];
  int logNext = 0, logCount = 0;
  char curReq[72] = "";
  void log(const char *fmt, ...) {
    char *l = logBuf[logNext];
    int n = snprintf(l, 96, "%7lu ", (unsigned long)(millis() / 100) );
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(l + n, 96 - n, fmt, ap);
    va_end(ap);
    Serial.printf("[airplay] %s\n", l);
    logNext = (logNext + 1) % LogLines;
    if (logCount < LogLines) logCount++;
  }
  /** The log, oldest first (time in tenths of a second since start). */
  String logText() {
    String t;
    for (int i = 0; i < logCount; i++) {
      t += logBuf[(logNext - logCount + i + LogLines) % LogLines];
      t += '\n';
    }
    return t;
  }

  void reply(const char *cseq, int code, const char *extra, const char *body = nullptr,
             const char *type = nullptr) {
    // The phone's OPTIONS every 2 s while it plays would push everything else out of the log.
    if (!(active && !strncmp(curReq, "OPTIONS", 7) && code == 200)) log("%s -> %d", curReq, code);
    char h[1024];
    int n = snprintf(h, sizeof h, "RTSP/1.0 %d %s\r\nCSeq: %s\r\nServer: AirTunes/105.1\r\n%s", code,
                     code == 200 ? "OK" : code == 501 ? "Not Implemented" : "Bad Request", cseq, extra ? extra : "");
    if (body) n += snprintf(h + n, sizeof h - n, "Content-Type: %s\r\nContent-Length: %u\r\n", type ? type : "text/parameters",
                            (unsigned)strlen(body));
    n += snprintf(h + n, sizeof h - n, "\r\n");
    sendAll(h, n);
    if (body) sendAll(body, strlen(body));
  }

  /** "Apple-Response": the challenge, our address and MAC, signed with the AirPort key. */
  bool challenge(const char *chal, char *out, size_t n) {
    if (!pkOk) return false;
    uint8_t c[32], buf[32];
    int cl = b64dec(chal, c, sizeof c);
    if (cl <= 0 || cl > 16) return false;
    memset(buf, 0, sizeof buf);
    memcpy(buf, c, cl);
    sockaddr_in me;
    socklen_t ml = sizeof me;
    getsockname(csock, (sockaddr *)&me, &ml);
    memcpy(buf + cl, &me.sin_addr.s_addr, 4);
    memcpy(buf + cl + 4, mac, 6);
    mbedtls_rsa_context *rsa = mbedtls_pk_rsa(pk);
    mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V15, MBEDTLS_MD_NONE);
    uint8_t sig[256];
    size_t sl = 0;
    if (mbedtls_pk_sign(&pk, MBEDTLS_MD_NONE, buf, 32, sig, sizeof sig, &sl, apRng, nullptr) != 0) return false;
    size_t ol = 0;
    if (mbedtls_base64_encode((unsigned char *)out, n, &ol, sig, sl) != 0) return false;
    out[ol] = 0;
    char *eq = strchr(out, '=');
    if (eq) *eq = 0;
    return true;
  }

  bool announceSdp(const char *sdp) {
    char v[600];
    l16 = false;
    if (sdpLine(sdp, "a=rtpmap:", v, sizeof v) && strstr(v, "L16")) l16 = true;
    else if (!strstr(v, "AppleLossless")) { log("codec %s not supported", v); return false; }
    if (!l16) {
      // a=fmtp:96 352 0 16 40 10 14 2 255 0 0 44100
      int pt = 0, fl = 352, v7a = 0, ss = 16, hm = 40, ih = 10, km = 14, ch = 2, mr = 255, mf = 0, br = 0, sr = 44100;
      if (sdpLine(sdp, "a=fmtp:", v, sizeof v))
        sscanf(v, "%d %d %d %d %d %d %d %d %d %d %d %d", &pt, &fl, &v7a, &ss, &hm, &ih, &km, &ch, &mr, &mf, &br, &sr);
      if (fl != ApFrames || ss != 16 || ch != 2 || sr != 44100) {
        log("format %d/%d/%d/%d not supported", fl, ss, ch, sr);
        return false;
      }
      if (alac) alac_free(alac);
      alac = alac_create(16, 2);
      alac->setinfo_max_samples_per_frame = fl;
      alac->setinfo_7a = v7a;
      alac->setinfo_sample_size = ss;
      alac->setinfo_rice_historymult = hm;
      alac->setinfo_rice_initialhistory = ih;
      alac->setinfo_rice_kmodifier = km;
      alac->setinfo_7f = ch;
      alac->setinfo_80 = mr;
      alac->setinfo_82 = mf;
      alac->setinfo_86 = br;
      alac->setinfo_8a_rate = sr;
      if (!alac_allocate_buffers(alac)) {
        log("no memory for the decoder");
        alac_free(alac);
        alac = nullptr;
        return false;
      }
    }
    encrypted = false;
    if (sdpLine(sdp, "a=rsaaeskey:", v, sizeof v) && pkOk) {
      uint8_t enc[300], key[256];
      int el = b64dec(v, enc, sizeof enc);
      mbedtls_rsa_context *rsa = mbedtls_pk_rsa(pk);
      mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA1);
      size_t kl = 0;
      int e = el == 256 ? mbedtls_rsa_pkcs1_decrypt(rsa, apRng, nullptr, &kl, enc, key, sizeof key) : -1;
      if (e != 0 || kl != 16) { log("AES key not read (%d, %u)", e, (unsigned)kl); return false; }
      mbedtls_aes_setkey_dec(&aes, key, 128);
      if (!sdpLine(sdp, "a=aesiv:", v, sizeof v) || b64dec(v, aesIv, sizeof aesIv) != 16) return false;
      encrypted = true;
    }
    log("%s, %s", l16 ? "PCM" : "ALAC", encrypted ? "encrypted" : "plain");
    return true;
  }

  // ------------------------------------------------------------------------------------ RTSP

  void handleRequest(char *req, const char *body, int blen) {
    char method[24] = "", cseq[16] = "0", v[200];
    sscanf(req, "%23s", method);
    {
      size_t l = strcspn(req, "\r\n");
      snprintf(curReq, sizeof curReq, "%.*s", (int)min(l, sizeof curReq - 1), req);
    }
    char *hdrs = strstr(req, "\r\n");
    hdrs = hdrs ? hdrs + 2 : req;
    header(hdrs, "CSeq", cseq, sizeof cseq);
    if (header(hdrs, "DACP-ID", v, sizeof v)) snprintf(dacpId, sizeof dacpId, "%s", v);
    if (header(hdrs, "Active-Remote", v, sizeof v)) snprintf(activeRemote, sizeof activeRemote, "%s", v);
    if (header(hdrs, "X-Apple-Client-Name", v, sizeof v)) snprintf(client, sizeof client, "%s", v);

    char extra[600] = "";
    if (header(hdrs, "Apple-Challenge", v, sizeof v)) {
      char resp[400];
      if (challenge(v, resp, sizeof resp)) snprintf(extra, sizeof extra, "Apple-Response: %s\r\n", resp);
    }
    size_t el = strlen(extra);

    if (!strcmp(method, "OPTIONS")) {
      snprintf(extra + el, sizeof extra - el,
               "Public: ANNOUNCE, SETUP, RECORD, PAUSE, FLUSH, TEARDOWN, OPTIONS, GET_PARAMETER, SET_PARAMETER\r\n");
      reply(cseq, 200, extra);
    } else if (!strcmp(method, "ANNOUNCE")) {
      char sdp[2048];
      int n = min(blen, (int)sizeof sdp - 1);
      memcpy(sdp, body, n);
      sdp[n] = 0;
      // The sender's name, if the header did not give it: "i=<name>" in the SDP.
      if (!client[0]) sdpLine(sdp, "\ni=", client, sizeof client);
      reply(cseq, announceSdp(sdp) ? 200 : 400, extra);
    } else if (!strcmp(method, "SETUP")) {
      if (header(hdrs, "Transport", v, sizeof v)) {
        const char *p = strstr(v, "control_port=");
        if (p) remoteCtrl = atoi(p + 13);
        p = strstr(v, "timing_port=");
        if (p) remoteTiming = atoi(p + 12);
      }
      snprintf(extra + el, sizeof extra - el,
               "Transport: RTP/AVP/UDP;unicast;mode=record;server_port=%u;control_port=%u;timing_port=%u\r\n"
               "Session: 1\r\nAudio-Jack-Status: connected; type=analog\r\n",
               ApPortAudio, ApPortControl, ApPortTiming);
      reply(cseq, 200, extra);
    } else if (!strcmp(method, "RECORD")) {
      startStream();
      snprintf(extra + el, sizeof extra - el, "Audio-Latency: 11025\r\n");
      reply(cseq, 200, extra);
    } else if (!strcmp(method, "FLUSH")) {
      header(hdrs, "RTP-Info", v, sizeof v);
      log("flush at %s (buffer %ld..%ld)", v, (long)playSeq, (long)highest);
      const char *fs = strstr(v, "seq=");
      flushSeq = fs ? (atoi(fs + 4) & 0xFFFF) : -1;
      resetBuffer();   // here at once, so a packet still on its way meets the FLUSH's check
      paused = true;
      flushReq = true;
      reply(cseq, 200, extra);
    } else if (!strcmp(method, "TEARDOWN")) {
      reply(cseq, 200, extra);
      endStream(paused);
    } else if (!strcmp(method, "SET_PARAMETER")) {
      header(hdrs, "Content-Type", v, sizeof v);
      if (!strncmp(v, "text/parameters", 15)) params(body, blen);
      else if (!strncmp(v, "application/x-dmap-tagged", 25)) dmap((const uint8_t *)body, blen);
      else if (!strncmp(v, "image/", 6)) {
        // Artwork small enough for rbuf; "image/none" (or nothing) = this song has none.
        uint8_t *copy = blen > 0 ? (uint8_t *)heap_caps_malloc(blen, MALLOC_CAP_SPIRAM) : nullptr;
        if (copy) { memcpy(copy, body, blen); pictures.setCover(copy, blen); }
        else pictures.clearCover();
      }
      reply(cseq, 200, extra);
    } else if (!strcmp(method, "GET_PARAMETER")) {
      char b[48];
      snprintf(b, sizeof b, "volume: %.6f\r\n", cfg.muted ? -144.0f : -30.0f + 30.0f * cfg.volume / 100.0f);
      reply(cseq, 200, extra, blen > 0 ? b : nullptr);
    } else {
      reply(cseq, 501, extra);   // GET /info, POST /feedback and the like: AirPlay 2, as shairport-sync's classic mode
    }
  }

  void params(const char *b, int n) {
    char t[256];
    n = min(n, (int)sizeof t - 1);
    memcpy(t, b, n);
    t[n] = 0;
    float db;
    unsigned long a, c, e;
    if (sscanf(t, "volume: %f", &db) == 1) {
      // -30 .. 0 dB from the phone's slider, -144 = off
      if (db <= -100) setOwnMute(true);
      else {
        int vol = (int)lroundf(constrain((db + 30) / 30 * 100, 0.0f, 100.0f));
        setOwnVolume(vol);
      }
    } else if (sscanf(t, "progress: %lu/%lu/%lu", &a, &c, &e) == 3) {
      progStart = a;
      progNow = c;
      progEnd = e;
      progAt = millis();
    }
  }

  /** Title, artist, album from the DMAP list (mlit with minm, asar, asal). */
  void dmap(const uint8_t *d, int n) {
    int i = 0;
    while (i + 8 <= n) {
      uint32_t tag = (uint32_t)d[i] << 24 | d[i + 1] << 16 | d[i + 2] << 8 | d[i + 3];
      uint32_t len = (uint32_t)d[i + 4] << 24 | d[i + 5] << 16 | d[i + 6] << 8 | d[i + 7];
      const uint8_t *v = d + i + 8;
      if (i + 8 + (int)len > n) break;
      auto copy = [&](char *out, size_t cap) {
        size_t l = min((size_t)len, cap - 1);
        memcpy(out, v, l);
        out[l] = 0;
      };
      if (tag == 'mlit') { dmap(v, len); }
      else if (tag == 'minm') copy(title, sizeof title);
      else if (tag == 'asar') copy(artist, sizeof artist);
      else if (tag == 'asal') copy(album, sizeof album);
      i += 8 + len;
    }
    if (title[0]) {
      char s[200];
      if (artist[0]) snprintf(s, sizeof s, "%s - %s", artist, title);
      else snprintf(s, sizeof s, "%s", title);
      songs.add(s, "AirPlay");
    }
    if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
  }

  void closeClient() {
    if (imgBuf) { free(imgBuf); imgBuf = nullptr; }
    if (csock >= 0) close(csock);
    csock = -1;
    rlen = 0;
    discard = 0;
  }

  void readRtsp() {
    int k = recv(csock, rbuf + rlen, RBufSize - 1 - rlen, 0);
    if (k <= 0) {
      log("sender closed (%d, errno %d)", k, k < 0 ? errno : 0);
      closeClient();
      endStream();
      return;
    }
    if (imgBuf) {
      // The rest of an artwork: into its own buffer; whole, to the picture worker (it frees it).
      int d = min(imgLen - imgHave, k);
      memcpy(imgBuf + imgHave, rbuf, d);
      imgHave += d;
      memmove(rbuf, rbuf + d, k - d);
      k -= d;
      if (imgHave >= imgLen) { pictures.setCover(imgBuf, imgLen); imgBuf = nullptr; }
      if (!k) return;
    }
    if (discard) {
      int d = min(discard, k);
      discard -= d;
      memmove(rbuf, rbuf + d, k - d);
      k -= d;
      if (!k) return;
    }
    rlen += k;
    rbuf[rlen] = 0;
    for (;;) {
      char *end = strstr(rbuf, "\r\n\r\n");
      if (!end) {
        if (rlen >= RBufSize - 1) rlen = 0;      // nonsense
        return;
      }
      int hlen = end + 4 - rbuf;
      char cl[16];
      end[2] = 0;                                 // the header block ends with one \r\n
      int blen = header(rbuf, "Content-Length", cl, sizeof cl) ? atoi(cl) : 0;
      if (hlen + blen > RBufSize - 1) {
        // Too big for rbuf (artwork): answer; a picture goes to its own buffer, anything else is skipped.
        char cseq[16] = "0", ct[40] = "";
        header(rbuf, "CSeq", cseq, sizeof cseq);
        header(rbuf, "Content-Type", ct, sizeof ct);
        snprintf(curReq, sizeof curReq, "SET_PARAMETER %s (%d bytes)", ct, blen);
        reply(cseq, 200, "");
        int have = rlen - hlen;
        if (!strncmp(ct, "image/", 6) && blen <= 2 * 1024 * 1024 &&
            (imgBuf = (uint8_t *)heap_caps_malloc(blen, MALLOC_CAP_SPIRAM))) {
          memcpy(imgBuf, rbuf + hlen, have);
          imgHave = have;
          imgLen = blen;
        } else {
          discard = blen - have;
        }
        rlen = 0;
        return;
      }
      if (rlen < hlen + blen) { end[2] = '\r'; return; }   // wait for the rest
      char saved = rbuf[hlen + blen];
      rbuf[hlen + blen] = 0;
      handleRequest(rbuf, rbuf + hlen, blen);
      rbuf[hlen + blen] = saved;
      int rest = rlen - hlen - blen;
      memmove(rbuf, rbuf + hlen + blen, rest);
      rlen = rest;
      rbuf[rlen] = 0;
      if (csock < 0) return;
    }
  }

  // ------------------------------------------------------------------------------------ RTP

  static int udpSocket(uint16_t port) {
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (sockaddr *)&a, sizeof a) != 0) { close(s); return -1; }
    int rcv = 64 * 1024;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
    return s;
  }

  void sendTo(int sock, uint16_t port, const uint8_t *d, size_t n) {
    if (!port || !clientIp) return;
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = clientIp;
    sendto(sock, d, n, 0, (sockaddr *)&a, sizeof a);
  }

  void askAgain(int32_t first, int count) {
    uint8_t r[8] = {0x80, 0xD5, 0x00, 0x01, (uint8_t)(first >> 8), (uint8_t)first, (uint8_t)(count >> 8),
                    (uint8_t)count};
    sendTo(ctrlSock, remoteCtrl, r, sizeof r);
    asked += count;
  }

  void rtp(const uint8_t *d, int len, bool again) {
    if (len < 13 || !active) return;
    if (knobPause) return;
    if ((d[1] & 0x7F) != 0x60) return;
    uint16_t seq = (uint16_t)d[2] << 8 | d[3];
    const uint8_t *pay = d + 12;
    int plen = len - 12;
    int32_t hi = highest;
    if (hi < 0) {
      // An empty buffer (start, FLUSH) begins with a fresh packet: not with one asked for again that comes
      // late, and not with one from before the FLUSH. Either would set the start far back, and the
      // playout would then wait for hundreds of packets that never come (pause, play: silence, 04.12.).
      if (again) return;
      int16_t behind = flushSeq >= 0 ? (int16_t)(seq - (uint16_t)flushSeq) : 0;
      if (behind < 0 && behind > -ApSlots) { late++; return; }   // far off: trust the packet, not the FLUSH
      flushSeq = -1;
    }
    int32_t ext = hi < 0 ? 0x10000 + seq : hi + (int16_t)(seq - (uint16_t)hi);
    if (hi >= 0 && (ext - hi > ApSlots || hi - ext > ApSlots)) {
      // A jump (the sender restarted the stream without FLUSH): start over here.
      resetBuffer();
      hi = -1;
      ext = 0x10000 + seq;
    }
    int32_t ps = playSeq;
    if (ps >= 0 && ext < ps) { late++; return; }
    if (again) resent++; else packets++;
    // A gap: ask for what is missing (not too much: a long gap is gone anyway).
    if (!again && hi >= 0 && ext > hi + 1) {
      int miss = ext - hi - 1;
      if (miss <= 64) askAgain((hi + 1) & 0xFFFF, miss);
      else { lost += miss; log("gap of %d packets at %u", miss, seq); }
    }
    if (!again && hi < 0) log("first packet %u%s", seq, paused ? ", playing again" : "");
    if (!again && paused) {       // the sender goes on after a pause without a new RECORD
      if (progAt) progAt = millis();
      paused = false;
    }

    static uint8_t plain[2048];
    static int16_t pcm[ApFrames * 2];
    if (plen > (int)sizeof plain) return;
    if (encrypted) {
      int n16 = plen & ~15;
      uint8_t iv[16];
      memcpy(iv, aesIv, 16);
      mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, n16, iv, pay, plain);
      memcpy(plain + n16, pay + n16, plen - n16);
    } else {
      memcpy(plain, pay, plen);
    }
    int frames = 0;
    if (l16) {
      frames = min(plen / 4, ApFrames);
      for (int i = 0; i < frames * 2; i++) pcm[i] = (int16_t)(plain[2 * i] << 8 | plain[2 * i + 1]);
    } else if (alac) {
      int outsize = sizeof pcm;
      alac_decode_frame(alac, plain, pcm, &outsize);
      frames = outsize / 4;
      if (frames <= 0 || frames > ApFrames) { badFrames++; return; }
    } else {
      return;
    }

    pcmSum += esp_rom_crc32_le(0, (const uint8_t *)pcm, frames * 4);
    xSemaphoreTake(slotLock, portMAX_DELAY);
    ApSlot &s = slots[ext & (ApSlots - 1)];
    memcpy(s.pcm, pcm, frames * 4);
    s.frames = frames;
    s.seq = ext;
    if (ext > highest) highest = ext;
    if (playSeq < 0) playSeq = ext;
    xSemaphoreGive(slotLock);
    lastPacketAt = millis();
  }

  static void ntpNow(uint8_t *out) {
    timeval tv;
    gettimeofday(&tv, nullptr);
    uint32_t sec = (uint32_t)tv.tv_sec + 2208988800u;
    uint32_t frac = (uint32_t)(((uint64_t)tv.tv_usec << 32) / 1000000);
    for (int i = 0; i < 4; i++) out[i] = sec >> (24 - 8 * i), out[4 + i] = frac >> (24 - 8 * i);
  }

  /** A timing request from the sender: answer as an NTP server would (we do not sync to it). */
  void timing(const uint8_t *d, int len, const sockaddr_in &from) {
    if (len < 32 || (d[1] & 0x7F) != 0x52) return;
    uint8_t r[32] = {0x80, 0xD3, 0x00, 0x07};
    memcpy(r + 8, d + 24, 8);
    ntpNow(r + 16);
    memcpy(r + 24, r + 16, 8);
    sendto(timeSock, r, sizeof r, 0, (const sockaddr *)&from, sizeof from);
  }

  // ------------------------------------------------------------------------------------ DACP

  /** The phone's remote port: "iTunes_Ctrl_<DACP-ID>._dacp._tcp", asked for by name (SRV) first, then by
   *  listing all "_dacp._tcp" (some phones answer only one of the two). 0 = not found. */
  uint16_t findRemote(const char *id) {
    char want[48];
    snprintf(want, sizeof want, "iTunes_Ctrl_%s", id);
    uint16_t port = 0;
    for (int tries = 0; tries < 2 && !port; tries++) {
      mdns_result_t *res = nullptr;
      if (mdns_query_srv(want, "_dacp", "_tcp", 1000, &res) == ESP_OK && res) port = res->port;
      if (res) mdns_query_results_free(res);
      if (port) break;
      res = nullptr;
      if (mdns_query_ptr("_dacp", "_tcp", 1500, 20, &res) == ESP_OK) {
        for (mdns_result_t *r = res; r; r = r->next)
          if (r->instance_name && !strcasecmp(r->instance_name, want)) port = r->port;
      }
      if (res) mdns_query_results_free(res);
    }
    return port;
  }

  /** In its own task: the lookup and the HTTP call take up to seconds, and the network task must keep
   *  taking the sound meanwhile (it lost ~190 packets per click, 04.12.). An empty command only looks up. */
  volatile bool remoteBusy = false;
  static void remoteTask(void *arg) {
    AirPlay *a = (AirPlay *)arg;
    a->runRemote();
    a->remoteBusy = false;
    vTaskDelete(nullptr);
  }

  void runRemote() {
    dacpPending = false;
    char id[24], cmd[64], ar[24];
    snprintf(id, sizeof id, "%s", dacpId);
    snprintf(cmd, sizeof cmd, "%s", dacpCmd);
    snprintf(ar, sizeof ar, "%s", activeRemote);
    uint32_t ipNum = clientIp;
    if (!id[0] || !ipNum) return;
    // The last phone's port: iOS keeps its DACP-ID and usually the port, and its mDNS answers come and go.
    static char knownId[24] = "";
    static uint16_t knownPort = 0;
    if (!dacpPort && knownPort && !strcmp(knownId, id)) dacpPort = knownPort;
    if (!dacpPort) {
      uint32_t t0 = millis();
      dacpPort = findRemote(id);
      if (!dacpPort) {
        log("phone's remote not found (%lu ms)", (unsigned long)(millis() - t0));
        if (cmd[0] && strncmp(cmd, "setproperty", 11)) toast("Phone not reachable");
        return;
      }
      log("phone's remote on port %u (%lu ms)", dacpPort, (unsigned long)(millis() - t0));
      snprintf(knownId, sizeof knownId, "%s", id);
      knownPort = dacpPort;
    }
    if (!cmd[0]) return;
    WiFiClient c;
    IPAddress ip(ipNum);
    if (!c.connect(ip, dacpPort, 1500)) {
      log("remote %s: no connection to port %u", cmd, dacpPort);
      if (strncmp(cmd, "setproperty", 11)) toast("Phone not reachable");
      dacpPort = 0;
      knownPort = 0;
      return;
    }
    c.printf("GET /ctrl-int/1/%s HTTP/1.1\r\nHost: %s:%u\r\nActive-Remote: %s\r\nConnection: close\r\n\r\n",
             cmd, ip.toString().c_str(), dacpPort, ar);
    uint32_t t0 = millis();
    while (c.connected() && !c.available() && millis() - t0 < 1500) delay(5);
    String line = c.readStringUntil('\n');
    line.trim();
    log("remote %s: %s", cmd, line.c_str());
    c.stop();
  }

  // ------------------------------------------------------------------------------------ tasks

  static void netTask(void *arg) { ((AirPlay *)arg)->netLoop(); }

  void netLoop() {
    lsock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int one = 1;
    setsockopt(lsock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(ApPortRtsp);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    bind(lsock, (sockaddr *)&a, sizeof a);
    listen(lsock, 2);
    audioSock = udpSocket(ApPortAudio);
    ctrlSock = udpSocket(ApPortControl);
    timeSock = udpSocket(ApPortTiming);
    static uint8_t pkt[2048];
    uint32_t timingAt = 0;
    for (;;) {
      fd_set rf;
      FD_ZERO(&rf);
      int mx = 0;
      auto add = [&](int s) { if (s >= 0) { FD_SET(s, &rf); mx = max(mx, s); } };
      add(lsock); add(csock); add(audioSock); add(ctrlSock); add(timeSock);
      timeval tv = {0, 50000};
      int n = select(mx + 1, &rf, nullptr, nullptr, &tv);
      if (n > 0) {
        if (FD_ISSET(lsock, &rf)) {
          sockaddr_in from;
          socklen_t fl = sizeof from;
          int s = accept(lsock, (sockaddr *)&from, &fl);
          if (s >= 0) {
            log("connect %s%s", inet_ntoa(from.sin_addr), csock >= 0 ? ", the old one is dropped" : "");
            // A new sender takes over.
            if (csock >= 0) { closeClient(); endStream(); }
            csock = s;
            clientIp = from.sin_addr.s_addr;
            client[0] = dacpId[0] = activeRemote[0] = 0;
            dacpPort = 0;
            setsockopt(csock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
          }
        }
        if (csock >= 0 && FD_ISSET(csock, &rf)) readRtsp();
        if (audioSock >= 0 && FD_ISSET(audioSock, &rf)) {
          int k = recv(audioSock, pkt, sizeof pkt, 0);
          if (k > 0) rtp(pkt, k, false);
        }
        if (ctrlSock >= 0 && FD_ISSET(ctrlSock, &rf)) {
          int k = recv(ctrlSock, pkt, sizeof pkt, 0);
          if (k > 4 && (pkt[1] & 0x7F) == 0x56) rtp(pkt + 4, k - 4, true);   // a packet asked for again
        }
        if (timeSock >= 0 && FD_ISSET(timeSock, &rf)) {
          sockaddr_in from;
          socklen_t fl = sizeof from;
          int k = recvfrom(timeSock, pkt, sizeof pkt, 0, (sockaddr *)&from, &fl);
          if (k > 0) timing(pkt, k, from);
        }
      }
      uint32_t now = millis();
      // Our own timing requests now and then (some senders wait for them before they send).
      if (active && remoteTiming && now - timingAt > 3000) {
        timingAt = now;
        uint8_t r[32] = {0x80, 0xD2, 0x00, 0x07};
        ntpNow(r + 24);
        sendTo(timeSock, remoteTiming, r, sizeof r);
      }
      if (parked && (kick || radio.source != SRC_AIRPLAY || (int32_t)(now - parkedUntil) >= 0)) {
        // Paused too long, or another source or standby chosen: let the phone go for good.
        parked = false;
        kick = false;
        releaseSource();
        title[0] = artist[0] = album[0] = 0;
        progAt = 0;
        paused = false;
        log("let go");
        if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
      }
      if (kick || (active && radio.source != SRC_AIRPLAY)) {
        // Another source was chosen on the board: let the phone go.
        kick = false;
        if (csock >= 0) closeClient();
        endStream();
      }
      // A sender gone without TEARDOWN (Wi-Fi lost): its connection stays open for a long time.
      if (active && !paused && lastPacketAt && now - lastPacketAt > 30000) {
        log("no sound for 30 s");
        closeClient();
        endStream();
      }
      if (dacpPending && !remoteBusy) {
        remoteBusy = true;
        if (xTaskCreatePinnedToCore(remoteTask, "dacp", 6144, this, 1, nullptr, 0) != pdPASS) {
          remoteBusy = false;
          dacpPending = false;
        }
      }
    }
  }

  static void playTask(void *arg) { ((AirPlay *)arg)->playLoop(); }

  void playLoop() {
    static int16_t pcm[(ApFrames + 1) * 2];
    bool started = false;
    float avg = ApTarget;
    uint32_t checkAt = 0, startedAt = 0;
    float target = ApTarget;
    bool calibrated = false;
    for (;;) {
      if (!active) { started = false; streaming = false; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
      if (flushReq) {
        flushReq = false;
        started = false;
        streaming = false;
        resetBuffer();
        audio.switchSource(true, 44100);         // what is in the ring goes too
      }
      int32_t hi = highest, ps = playSeq;
      if (hi < 0 || ps < 0) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
      int depth = hi - ps + 1;
      if (!started) {
        // Begin at the first packet that is there (the first ones may have been lost, or the phone went on
        // further along after a pause): only then count what is buffered.
        if (depth > 0 && slots[ps & (ApSlots - 1)].seq != ps) {
          xSemaphoreTake(slotLock, portMAX_DELAY);
          if (playSeq == ps) {
            while (ps < hi && slots[ps & (ApSlots - 1)].seq != ps) ps++;
            playSeq = ps;
          }
          xSemaphoreGive(slotLock);
          ps = playSeq;
          depth = hi - ps + 1;
        }
        // Wait for the buffer (or start with what came if the sender sends less, e.g. a short sound).
        if (depth <= 0 || (depth < ApStart && millis() - lastPacketAt < 400)) {
          vTaskDelay(pdMS_TO_TICKS(5));
          continue;
        }
        started = true;
        log("playout from %ld, %d packets buffered", (long)ps, depth);
        avg = depth;
        startedAt = millis();
        calibrated = false;
      }
      if (depth <= 0) {
        // Ran dry (the sender stopped, or Wi-Fi): wait for the buffer again. Never spin here: this task
        // has a higher priority than the idle task, and the task watchdog restarts the board (03.12.).
        if (started) {
          log("buffer ran dry at %ld (lost %lu, drift %lu)", (long)ps, (unsigned long)lost, (unsigned long)drift);
          // The phone pauses by just stopping (no FLUSH): show it as paused, the time bar stops. The next
          // packet clears it again.
          if (millis() - lastPacketAt > 300) {
            if (progAt) {   // keep the song position where it stopped
              progNow += (uint32_t)((uint64_t)(millis() - progAt) * 441 / 10);
              progAt = millis();
            }
            paused = true;
          }
        }
        started = false;
        streaming = false;
        vTaskDelay(pdMS_TO_TICKS(5));
        continue;
      }
      // Missing: wait a moment for the packet asked for again while there is time, then silence.
      bool here = slots[ps & (ApSlots - 1)].seq == ps;
      if (!here) {
        // A long run missing (the phone paused without FLUSH and went on further along): those packets are
        // not coming, jump to the next one there instead of waiting 40 ms for each (7 s of silence, 04.12.).
        int run = 1;
        while (run < depth && slots[(ps + run) & (ApSlots - 1)].seq != ps + run) run++;
        if (run >= 8 && run < depth) {
          xSemaphoreTake(slotLock, portMAX_DELAY);
          if (playSeq == ps) playSeq = ps + run;
          xSemaphoreGive(slotLock);
          lost += run;
          log("skipped %d missing packets at %ld", run, (long)ps);
          continue;
        }
      }
      if (!here && depth > 20 && millis() - lastPacketAt < 1000) {
        static uint32_t waitSince = 0;
        static int32_t waitFor = -1;
        if (waitFor != ps) { waitFor = ps; waitSince = millis(); }
        if (millis() - waitSince < 40) { vTaskDelay(pdMS_TO_TICKS(2)); continue; }
      }
      // Take it (or silence) and move on, under the lock: the network task may reset the buffer meanwhile.
      int frames = 0;
      bool moved = false;
      xSemaphoreTake(slotLock, portMAX_DELAY);
      if (playSeq == ps) {
        ApSlot &s = slots[ps & (ApSlots - 1)];
        if (s.seq == ps) {
          frames = s.frames;
          memcpy(pcm, s.pcm, frames * 4);
          s.seq = -1;
        }
        playSeq = ps + 1;
        moved = true;
      }
      xSemaphoreGive(slotLock);
      if (!moved) { vTaskDelay(1); continue; }
      if (!frames) {
        frames = ApFrames;
        memset(pcm, 0, frames * 4);
        lost++;
      }
      // Drift: the buffer slowly fills or empties when the phone's clock and the I2S clock differ. The
      // level to hold is measured 2 s after the start (the player's ring takes ~40 packets at first). Then
      // every 200 ms: drop or repeat one sample while the average is off by more than 10 packets (80 ms);
      // far off (a burst), skip whole packets.
      avg = avg * 0.98f + depth * 0.02f;
      uint32_t now = millis();
      if (!calibrated) {
        if (now - startedAt > 2000) { calibrated = true; target = avg; }
      } else if (now - checkAt > 200) {
        checkAt = now;
        if (avg > target + 120 && depth > target + 120) { drift++; continue; }   // skip this packet
        if (avg > target + 10 && frames > 1) { frames--; drift++; }
        else if (avg < target - 10) {
          pcm[frames * 2] = pcm[frames * 2 - 2];
          pcm[frames * 2 + 1] = pcm[frames * 2 - 1];
          frames++;
          drift++;
        }
      }
      streaming = true;
      // pushFrames waits while the ring is full: that paces this loop. If it gives up at once (the source
      // changed), wait a little instead of running through the buffer.
      if (radio.source != SRC_AIRPLAY || !audio.pushFrames(pcm, frames)) vTaskDelay(pdMS_TO_TICKS(8));
    }
  }
#endif
};
static AirPlay airplay;
