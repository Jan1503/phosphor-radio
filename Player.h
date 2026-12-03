// Audio: PixTone datagrams -> stereo ring -> adaptive jitter cushion -> volume -> I2S (MAX98357A).
//
// Stereo (default): two MAX98357A in parallel on BCLK/LRC/DIN; each picks its channel by the voltage on
// its own SD pin (> 1.4 V left, 0.77..1.4 V right, below that the (L+R)/2 mix), wired at the amps.
// GPIO 7 is then not used. Mono (cfg.stereo off): one amp, both I2S channels carry (L+R)/2 and GPIO 7
// switches its SD pin (high = left channel on, low = off after 2 s of silence).
//
// Jitter cushion (as on the reTerminal): a stream starts once the ring holds cfg.cushionStart ms. Each
// underrun after the first 3 s of a stream adds 30 ms, up to 300 ms. More than 120 ms above the target is
// dropped from the old end, so the delay cannot grow. Clock drift between verpixeld and the I2S crystal
// is held by dropping or repeating one sample now and then.
//
// Packets go to their place in the ring by their sample index, not simply after the last one. A gap is
// filled with silence at first; when the packet (or verpixeld's second copy, 22.5 ms later: "dup":1 in
// /status) arrives before that spot is played, it fills the gap. Copies of packets already here are dropped.
#pragma once
#include <math.h>

static const int SampleRate = 48000;
static const int PacketFrames = 360;            // 7.5 ms
static const int RingBits = 15;                 // 32768 stereo frames = 682 ms
static const uint32_t RingSize = 1u << RingBits;
static const uint32_t RingMask = RingSize - 1;
static const int BlockFrames = 240;             // 5 ms per I2S write
static const int FftSize = 512;
static const int Bands = 16;

struct Audio {
  uint32_t ring[RingSize];                      // one frame: left in the low half, right in the high half
  volatile uint32_t w = 0, r = 0;               // write (receiver) and read (player) positions
  volatile bool flushReq = false;
  volatile uint32_t flushTo = 0;                // where the new stream starts in the ring
  volatile bool live = false;                   // packets arrive
  volatile uint32_t lastPacket = 0;             // millis()
  uint32_t streamStart = 0;
  bool buffering = true;
  uint16_t targetMs = 100;
  uint32_t underruns = 0, overruns = 0, packets = 0;
  uint32_t holes = 0, filled = 0, late = 0, dups = 0;   // gaps opened, gaps filled later, too late, copies
  uint32_t sampleBase = 0;                      // ring position = sample index - sampleBase
  bool haveBase = false;
  uint32_t seenSeq[64];                         // seq + 1 of recent packets, to drop second copies

  /** Packets that were never there in time: what you hear as a gap. */
  uint32_t lost() const { return holes > filled ? holes - filled : 0; }
  int32_t gainQ15 = 0;                          // current gain, glides to the wanted one
  float levelPeak = 0;                          // 0..1, for the LED
  int16_t scope[FftSize];                       // last samples, for the spectrum
  volatile uint32_t scopePos = 0;
  float bands[Bands];                           // 0..1, for the display
  I2SClass i2s;
  bool ampOn = false;
  uint32_t silentSince = 0;
  volatile uint8_t toneChannel = 0;             // test tone: 1 left, 2 right, 3 both
  volatile uint32_t toneUntil = 0;
  uint32_t tonePhase = 0;

  /** 1 kHz on one channel for 3 s, to tell the two amps apart. */
  void tone(uint8_t channel) { toneChannel = channel; toneUntil = millis() + 3000; }

  uint16_t fillMs() const { return (uint16_t)((w - r) * 1000u / SampleRate); }

  void begin() {
    targetMs = cfg.cushionStart;
    if (!cfg.stereo) {
      pinMode(PIN_AMP_SD, OUTPUT);
      digitalWrite(PIN_AMP_SD, LOW);
    }
    i2s.setPins(PIN_I2S_BCLK, PIN_I2S_LRC, PIN_I2S_DOUT);
    if (!i2s.begin(I2S_MODE_STD, SampleRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO))
      Serial.println("[audio] I2S start failed");
    xTaskCreatePinnedToCore(playerTask, "player", 4096, this, 5, nullptr, 1);
  }

  // ---- receiver side (AsyncUDP task) ----

  void takePacket(const uint8_t *d, size_t len) {
    if (len < 16) return;
    uint32_t seq, sample;
    uint16_t flags;
    memcpy(&seq, d + 4, 4);
    memcpy(&sample, d + 8, 4);
    memcpy(&flags, d + 12, 2);
    size_t frames = (len - 16) / 4;
    const int16_t *pcm = (const int16_t *)(d + 16);
    uint32_t now = millis();
    bool resumed = !live || now - lastPacket > 500;

    // A second copy of a packet that is already here.
    uint32_t &seen = seenSeq[seq & 63];
    if (!resumed && !(flags & 1) && seen == seq + 1) { dups++; return; }
    seen = seq + 1;
    lastPacket = now;
    packets++;

    if ((flags & 1) || resumed || !haveBase) {
      // A new stream: it starts at the write position.
      if ((flags & 1) || resumed) { flushTo = w; flushReq = true; }
      sampleBase = sample - w;
      haveBase = true;
      if (resumed) streamStart = now;
    }
    uint32_t pos = sample - sampleBase;
    int32_t ahead = (int32_t)(pos - w);
    if (ahead > 40 * PacketFrames || ahead < -(int32_t)RingSize / 2) {
      // More than 300 ms ahead (the largest cushion): a jump the copies cannot fill (verpixeld paused or
      // skipped). Shorter gaps stay open for late copies.
      flushTo = w;
      flushReq = true;
      sampleBase = sample - w;
      pos = w;
      ahead = 0;
    }
    uint32_t rd = flushReq ? flushTo : r;
    if ((int32_t)(pos + frames - rd) <= 0) { late++; return; }   // all of it played already
    if (ahead > 0) {
      // A gap: silence for now, a later copy may still fill it.
      holes += (ahead + PacketFrames / 2) / PacketFrames;
      for (int32_t i = 0; i < ahead; i++) ring[(w + i) & RingMask] = 0;
    } else if (ahead < 0) {
      filled++;                                              // a gap filled before it was played
    }
    live = true;
    for (size_t i = 0; i < frames; i++) {
      uint32_t at = pos + i;
      if ((int32_t)(at - rd) < 0) continue;                 // this part was played already
      if (at - rd >= RingSize - 1) { overruns++; break; }    // the player is stuck; drop
      ring[at & RingMask] = (uint16_t)pcm[2 * i] | ((uint32_t)(uint16_t)pcm[2 * i + 1] << 16);
    }
    if ((int32_t)(pos + frames - w) > 0) w = pos + frames;
  }

  // ---- player side (own task on core 1) ----

  static void playerTask(void *arg) { ((Audio *)arg)->playerLoop(); }

  void playerLoop() {
    static int16_t out[BlockFrames * 2];
    uint32_t driftAt = 0;
    int32_t driftSum = 0, driftN = 0;
    for (;;) {
      uint32_t now = millis();
      if (flushReq) {
        flushReq = false;
        r = flushTo;
        buffering = true;
      }
      if (live && now - lastPacket > 500) live = false;

      uint32_t fill = w - r;
      uint32_t target = (uint32_t)targetMs * SampleRate / 1000;
      bool play = false;
      if (buffering) {
        if (fill >= target && fill >= BlockFrames) buffering = false;
      }
      if (!buffering) {
        if (fill >= BlockFrames) play = true;
        else {
          // Underrun. Count it only when packets still arrive (an ended stream is no underrun) and the
          // stream runs for more than 3 s (the first seconds of Wi-Fi are always rough).
          buffering = true;
          if (live) {
            underruns++;
            if (now - streamStart > 3000 && targetMs < 300) targetMs = min<uint16_t>(300, targetMs + 30);
          }
        }
      }

      // Too much: drop from the old end, so the delay stays near the target.
      if (play && fill > target + SampleRate * 120 / 1000) {
        r = w - target;
        overruns++;
        fill = target;
      }

      // Drift: average the fill over a second, then drop or repeat one sample per block while it is off.
      int adjust = 0;
      if (play) {
        driftSum += (int32_t)fill - (int32_t)target;
        driftN++;
        if (now - driftAt > 1000) {
          driftAt = now;
          int32_t avg = driftN ? driftSum / driftN : 0;
          driftSum = driftN = 0;
          int32_t tol = SampleRate * 15 / 1000;
          drift = avg > tol ? 1 : avg < -tol ? -1 : 0;
        }
        adjust = drift;
      }

      // Gain glides to the wanted level (no clicks when the volume jumps).
      uint8_t vol = effectiveVolume();
      int32_t want = effectiveMute() ? 0 : (int32_t)(32768.0f * powf(vol / 100.0f, 2.0f));
      float peak = 0;
      bool stereo = cfg.stereo;
      uint8_t toneCh = (int32_t)(now - toneUntil) < 0 ? toneChannel : 0;
      for (int i = 0; i < BlockFrames; i++) {
        int16_t l = 0, rr = 0;
        if (play) {
          if (adjust > 0 && i == BlockFrames / 2) r = r + 1;               // drop one frame
          uint32_t f = ring[r & RingMask];
          if (!(adjust < 0 && i == BlockFrames / 2)) r = r + 1;            // repeat one frame
          l = (int16_t)(f & 0xFFFF);
          rr = (int16_t)(f >> 16);
          scope[scopePos++ & (FftSize - 1)] = (int16_t)(((int32_t)l + rr) >> 1);
        }
        gainQ15 += (want - gainQ15) / 64;
        int32_t vl = ((int32_t)l * gainQ15) >> 15, vr = ((int32_t)rr * gainQ15) >> 15;
        if (!stereo) vl = vr = (vl + vr) >> 1;
        if (toneCh) {
          // A quiet 1 kHz test tone, whatever the volume, on the chosen channel only.
          int16_t t = (int16_t)(4000.0f * sinf(2 * PI * (tonePhase++ % 48) / 48.0f));
          vl = (toneCh & 1) ? t : 0;
          vr = (toneCh & 2) ? t : 0;
        }
        float a = fabsf((abs(vl) > abs(vr) ? vl : vr) / 32768.0f);
        if (a > peak) peak = a;
        out[2 * i] = (int16_t)vl;
        out[2 * i + 1] = (int16_t)vr;
      }
      levelPeak = levelPeak * 0.9f + peak * 0.1f;

      // Mono with one amp: amplifier off after 2 s of silence (no hiss), on before the first sound.
      // Stereo: the SD pins are wired at the amps to pick the channel; GPIO 7 stays out of it.
      if (!stereo) {
        if (play || toneCh) {
          silentSince = 0;
          if (!ampOn) { digitalWrite(PIN_AMP_SD, HIGH); ampOn = true; }
        } else if (ampOn) {
          if (!silentSince) silentSince = now;
          else if (now - silentSince > 2000) { digitalWrite(PIN_AMP_SD, LOW); ampOn = false; }
        }
      }
      if (!play) memset(scope, 0, sizeof scope);
      i2s.write((uint8_t *)out, sizeof out);   // blocks until the DMA has room: this paces the loop
    }
  }
  int drift = 0;

  // ---- spectrum for the display (called from the display task) ----

  void spectrum() {
    static float re[FftSize], im[FftSize], win[FftSize];
    static bool haveWin = false;
    if (!haveWin) {
      for (int i = 0; i < FftSize; i++) win[i] = 0.5f - 0.5f * cosf(2 * PI * i / (FftSize - 1));
      haveWin = true;
    }
    uint32_t p = scopePos;
    for (int i = 0; i < FftSize; i++) {
      re[i] = scope[(p + i) & (FftSize - 1)] / 32768.0f * win[i];
      im[i] = 0;
    }
    fft(re, im, FftSize);
    // 16 bands, logarithmic from about 60 Hz to 16 kHz (bin width 93.75 Hz).
    static const uint16_t edges[Bands + 1] = {1, 2, 3, 4, 5, 7, 9, 12, 16, 21, 28, 37, 49, 65, 86, 120, 171};
    for (int b = 0; b < Bands; b++) {
      float m = 0;
      for (int k = edges[b]; k < edges[b + 1]; k++) {
        float v = sqrtf(re[k] * re[k] + im[k] * im[k]);
        if (v > m) m = v;
      }
      float db = 20.0f * log10f(m + 1e-6f);             // about -60 .. +20
      float level = constrain((db + 45.0f) / 55.0f, 0.0f, 1.0f);
      bands[b] = level > bands[b] ? level : bands[b] * 0.85f;   // fast up, slow fall
    }
  }

  static void fft(float *re, float *im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
      int bit = n >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
      float ang = -2 * PI / len;
      float wr = cosf(ang), wi = sinf(ang);
      for (int i = 0; i < n; i += len) {
        float cr = 1, ci = 0;
        for (int k = 0; k < len / 2; k++) {
          int a = i + k, b = i + k + len / 2;
          float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
          re[b] = re[a] - tr; im[b] = im[a] - ti;
          re[a] += tr; im[a] += ti;
          float ncr = cr * wr - ci * wi;
          ci = cr * wi + ci * wr;
          cr = ncr;
        }
      }
    }
  }
};
static Audio audio;

// ---- volume from the board (encoder, web page, serial) ----
// One volume for the board: verpixeld reads it from /status and gives it to the other panels; its own
// VVOL sets the same value (RAM only, the saved level stays the board's own).
static void showVolume() {
  g_volumeShownAt = millis();
  g_volumeOverlay = true;
  if (g_vfdTask) xTaskNotifyGive(g_vfdTask);   // draw it now, not at the next frame
}

static void setOwnVolume(int v) {
  cfg.volume = constrain(v, 0, 100);
  if (cfg.volume > 0) cfg.muted = false;
  host.hostVolume = false;
  saveSoon();
  showVolume();
}

static void setOwnMute(bool m) {
  cfg.muted = m;
  host.hostVolume = false;
  saveSoon();
  showVolume();
}
