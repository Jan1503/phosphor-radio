// Player: PixTone datagrams (or the internet radio's decoder) -> stereo ring -> adaptive jitter cushion ->
// tone, volume -> I2S (MAX98357A, PCM5102A).
//
// The radio (Radio.h) writes decoded sound with pushFrames(): it waits while the ring is full, so the ring
// paces the decoder; no drift correction then (the decoder follows the I2S clock). The I2S clock follows the
// source: 48 kHz for verpixeld, the stream's rate (mostly 44.1 kHz) for the radio.
//
// Stereo (default): two MAX98357A in parallel on BCLK/LRC/DIN; each picks its channel by the voltage on
// its own SD pin (> 1.4 V left, 0.77..1.4 V right, below that the (L+R)/2 mix), wired at the amps.
// Mono (cfg.stereo off): one amp, both I2S channels carry (L+R)/2 and GPIO 7 switches its SD pin (high =
// left channel on, low = off).
// One amp with a stereo line out (cfg.stereo on, SD on GPIO 7): the amp's own SD resistor (Adafruit: 1 MOhm
// to Vin) selects its (L+R)/2 mix, so GPIO 7 only ever pulls SD low (off) or lets go (input): driven high it
// would pick the left channel alone. The PCM5102A gets real stereo.
// The amp is off after 2 s of silence, and always while "Speaker" (cfg.speaker) is off: line out only.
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

static const int SampleRate = 48000;           // verpixeld's rate; the radio sets its own
static const int PacketFrames = 360;            // 7.5 ms
static const int RingBits = 15;                 // 32768 stereo frames = 682 ms
static const uint32_t RingSize = 1u << RingBits;
static const uint32_t RingMask = RingSize - 1;
static const int BlockFrames = 240;             // 5 ms per I2S write
static const int FftSize = 512;
static const int Bands = 16;
static const int Bands32 = 32;
static const int ScopeLen = 512;                // stereo frames kept for the scope and the goniometer

/** One second-order filter (transposed direct form II), two channels. */
struct Biquad {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
  float z1[2] = {0, 0}, z2[2] = {0, 0};
  bool on = false;
  inline float run(float x, int ch) {
    float y = b0 * x + z1[ch];
    z1[ch] = b1 * x - a1 * y + z2[ch];
    z2[ch] = b2 * x - a2 * y;
    return y;
  }
  /** RBJ shelving filter: low (high = false) or high shelf at f Hz, gain in dB, slope 1. */
  void shelf(bool high, float f, float db, float fs) {
    bool was = on;
    on = db != 0;
    if (!on) return;
    // Switched on again: start from rest, not from what was left in it when it went off (a click).
    if (!was) { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
    float A = powf(10, db / 40), w = 2 * PI * f / fs, c = cosf(w), s = sinf(w);
    float alpha = s / 2 * sqrtf(2), sq = 2 * sqrtf(A) * alpha;
    float B0, B1, B2, A0, A1, A2;
    if (!high) {
      B0 = A * ((A + 1) - (A - 1) * c + sq); B1 = 2 * A * ((A - 1) - (A + 1) * c); B2 = A * ((A + 1) - (A - 1) * c - sq);
      A0 = (A + 1) + (A - 1) * c + sq;      A1 = -2 * ((A - 1) + (A + 1) * c);    A2 = (A + 1) + (A - 1) * c - sq;
    } else {
      B0 = A * ((A + 1) + (A - 1) * c + sq); B1 = -2 * A * ((A - 1) + (A + 1) * c); B2 = A * ((A + 1) + (A - 1) * c - sq);
      A0 = (A + 1) - (A - 1) * c + sq;      A1 = 2 * ((A - 1) - (A + 1) * c);     A2 = (A + 1) - (A - 1) * c - sq;
    }
    b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
  }
  /** RBJ peaking filter: a bell at f Hz, gain in dB, bandwidth q (0.7 = about two octaves wide). */
  void peak(float f, float db, float q, float fs) {
    bool was = on;
    on = db != 0;
    if (!on) return;
    if (!was) { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
    float A = powf(10, db / 40), w = 2 * PI * f / fs, c = cosf(w), alpha = sinf(w) / (2 * q);
    float A0 = 1 + alpha / A;
    b0 = (1 + alpha * A) / A0; b1 = -2 * c / A0; b2 = (1 - alpha * A) / A0;
    a1 = -2 * c / A0; a2 = (1 - alpha / A) / A0;
  }
};

// Where the bass control works (Hz): small speakers give little below their resonance, so the bell sits
// just above it; chosen by ear (Sound, "Bass at").
static const uint16_t BassFreqs[] = {80, 120, 160, 200, 250};
static const int BassFreqCount = 5;

struct Player {
  // One frame: left in the low half, right in the high half. 128 KB: in PSRAM where there is some (the
  // internal RAM is wanted by Wi-Fi, TLS and the radio decoder), else from the internal heap at the start.
  uint32_t *ring = nullptr;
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
  volatile uint32_t gapMax = 0;                 // longest time between two packets (ms), the loss log resets it
  /** Amp on or off by its SD pin (push-pull in mono, open drain in stereo: see begin()). */
  void ampSwitch(bool on) {
    digitalWrite(PIN_AMP_SD, on ? HIGH : LOW);
    ampOn = on;
  }
  // Bass (a bell at cfg.bassHz, where the speakers still play) and treble (shelf at 4 kHz), balance; set
  // from the menu, worked in by the player. A boost is kept from clipping by the limiter at the output, not by
  // turning everything down (that made "+6 bass" sound like "6 dB quieter").
  Biquad lowShelf, highShelf;
  volatile bool eqDirty = true;
  float balL = 1, balR = 1;
  float limGain = 1;                            // the output limiter's gain, 0..1
  volatile float blockL = 0, blockR = 0;        // peak of the last block per channel (before the volume), VU
  volatile float rmsL = 0, rmsR = 0;            // RMS of the last block per channel (before the volume)
  int16_t scopeL[ScopeLen], scopeR[ScopeLen];   // the last frames per channel (before the volume)
  volatile uint32_t scopePos2 = 0;
  float bands32[Bands32];                       // 0..1, 32 log bands, for the full-screen spectrum
  volatile uint8_t toneChannel = 0;             // test tone: 1 left, 2 right, 3 both
  volatile uint32_t toneUntil = 0;
  volatile float toneAmp = 4000;                // the test tone is quiet; the alarm beep louder
  uint32_t tonePhase = 0;

  /** 1 kHz on one channel for 3 s, to tell the two amps apart. */
  void tone(uint8_t channel) { toneAmp = 4000; toneChannel = channel; toneUntil = millis() + 3000; }

  volatile uint32_t rate = SampleRate;          // what I2S runs at now
  volatile uint32_t wantRate = SampleRate;      // what the source needs; the player switches
  volatile bool paced = false;                  // the radio fills the ring (waits when full): no drift fix
  static const uint16_t PacedTargetMs = 400;    // cushion for the radio: its own buffer holds seconds
  volatile bool pushAbort = false;              // ends a pushFrames() that waits
  volatile uint32_t pushed = 0;                 // frames the radio gave (to check its real rate)

  uint16_t fillMs() const { return (uint16_t)((uint64_t)(w - r) * 1000u / rate); }

  /** Changes the source: drops what is in the ring, sets the rate and the pacing. */
  void switchSource(bool radio, uint32_t newRate) {
    paced = radio;
    wantRate = newRate;
    flushTo = w;
    flushReq = true;
    live = false;
    haveBase = false;
    streamStart = millis();
    if (!radio) targetMs = cfg.cushionStart;
  }

  /**
   * Decoded sound from the radio: stereo s16 frames, appended at w. Waits (up to 400 ms) while the ring
   * holds more than the cushion plus 60 ms: that paces the decoder. false = given up (aborted, stuck player).
   */
  bool pushFrames(const int16_t *pcm, uint32_t frames) {
    uint32_t cap = (uint32_t)(PacedTargetMs + 60) * rate / 1000;
    uint32_t t0 = millis();
    while (true) {
      if (pushAbort || !paced) return false;
      uint32_t rd = flushReq ? flushTo : r;
      if (w - rd + frames <= cap) break;
      if (millis() - t0 > 400) { overruns++; return false; }
      vTaskDelay(pdMS_TO_TICKS(4));
    }
    uint32_t pos = w;
    for (uint32_t i = 0; i < frames; i++)
      ring[(pos + i) & RingMask] = (uint16_t)pcm[2 * i] | ((uint32_t)(uint16_t)pcm[2 * i + 1] << 16);
    w = pos + frames;
    pushed += frames;
    uint32_t now = millis();
    if (!live) streamStart = now;
    lastPacket = now;
    live = true;
    return true;
  }

  void begin() {
    ring = (uint32_t *)heap_caps_calloc(RingSize, sizeof(uint32_t),
                                        psramFound() ? MALLOC_CAP_SPIRAM : MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!ring) { Serial.println("[audio] no memory for the ring"); delay(2000); ESP.restart(); }
    targetMs = cfg.cushionStart;
    // Mono drives SD high (left channel); stereo only pulls it low or lets go (open drain: the amp's own
    // resistor then selects its mix). Set once here: pinMode in the player task (each amp switch) crashed it.
    pinMode(PIN_AMP_SD, cfg.stereo ? OUTPUT_OPEN_DRAIN : OUTPUT);
    digitalWrite(PIN_AMP_SD, LOW);     // amp off until sound comes
    if (PIN_DAC_MUTE >= 0) {
      pinMode(PIN_DAC_MUTE, OUTPUT);
      digitalWrite(PIN_DAC_MUTE, LOW);   // PCM5102A soft mute until sound comes
    }
    i2s.setPins(PIN_I2S_BCLK, PIN_I2S_LRC, PIN_I2S_DOUT);
    if (!i2s.begin(I2S_MODE_STD, SampleRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO))
      Serial.println("[audio] I2S start failed");
    xTaskCreatePinnedToCore(playerTask, "player", 4096, this, 5, nullptr, 1);
  }

  // ---- receiver side (AsyncUDP task) ----

  void takePacket(const uint8_t *d, size_t len) {
    if (len < 16 || paced) return;           // the radio plays: verpixeld's sound is not wanted now
    uint32_t seq, sample;
    uint16_t flags;
    memcpy(&seq, d + 4, 4);
    memcpy(&sample, d + 8, 4);
    memcpy(&flags, d + 12, 2);
    size_t frames = (len - 16) / 4;
    const int16_t *pcm = (const int16_t *)(d + 16);
    uint32_t now = millis();
    bool resumed = !live || now - lastPacket > 500;
    if (!resumed && now - lastPacket > gapMax) gapMax = now - lastPacket;   // longest silence of the air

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

  static void playerTask(void *arg) { ((Player *)arg)->playerLoop(); }

  void playerLoop() {
    static int16_t out[BlockFrames * 2];
    // Watchdog: this loop runs every 5 ms; if it hangs for 10 s the board restarts (and a new firmware
    // that hangs here goes back to the old one).
    esp_task_wdt_add(nullptr);
    uint32_t driftAt = 0;
    int32_t driftSum = 0, driftN = 0;
    for (;;) {
      esp_task_wdt_reset();
      uint32_t now = millis();
      if (flushReq) {
        flushReq = false;
        r = flushTo;
        buffering = true;
      }
      if (wantRate != rate) {
        // The source changed its rate (radio 44.1 kHz, verpixeld 48 kHz): I2S follows, the filters too.
        uint32_t nr = wantRate;
        if (!i2s.configureTX(nr, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO))
          Serial.printf("[audio] I2S %lu Hz failed\n", (unsigned long)nr);
        rate = nr;
        eqDirty = true;
      }
      bool pacedNow = paced;
      if (live && now - lastPacket > 500) live = false;

      uint32_t fill = w - r;
      uint32_t target = (uint32_t)(pacedNow ? PacedTargetMs : targetMs) * rate / 1000;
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
            if (!pacedNow && now - streamStart > 3000 && targetMs < 300) targetMs = min<uint16_t>(300, targetMs + 30);
          }
        }
      }

      // Too much: drop from the old end, so the delay stays near the target.
      if (play && !pacedNow && fill > target + rate * 120 / 1000) {
        r = w - target;
        overruns++;
        fill = target;
      }

      // Drift: average the fill over a second, then drop or repeat one sample per block while it is off.
      int adjust = 0;
      if (play && !pacedNow) {
        driftSum += (int32_t)fill - (int32_t)target;
        driftN++;
        if (now - driftAt > 1000) {
          driftAt = now;
          int32_t avg = driftN ? driftSum / driftN : 0;
          driftSum = driftN = 0;
          int32_t tol = rate * 15 / 1000;
          drift = avg > tol ? 1 : avg < -tol ? -1 : 0;
        }
        adjust = drift;
      }

      if (eqDirty) {
        eqDirty = false;
        lowShelf.peak(cfg.bassHz, cfg.bass, 0.7f, rate);
        highShelf.shelf(true, 4000, cfg.treble, rate);
        balL = cfg.balance > 0 ? 1 - cfg.balance / 10.0f : 1;
        balR = cfg.balance < 0 ? 1 + cfg.balance / 10.0f : 1;
      }

      // Gain glides to the wanted level (no clicks when the volume jumps).
      uint8_t vol = effectiveVolume();
      // A smoke alarm silences the source (it runs on, unheard) and beeps whatever volume, mute and standby say.
      bool alarm = smoke.active(), beep = smoke.beeping();
      if (!beep) smoke.restart();
      int32_t want = alarm || effectiveMute() ? 0 : (int32_t)(32768.0f * powf(vol / 100.0f, 2.0f));
      float peak = 0, pkL = 0, pkR = 0, sqL = 0, sqR = 0;
      bool stereo = cfg.stereo;
      bool eq = lowShelf.on || highShelf.on;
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
        // The last 63 steps one by one: the division alone stops there, and "mute" stayed faintly audible.
        int32_t gap = want - gainQ15;
        gainQ15 += gap / 64 ? gap / 64 : (gap > 0) - (gap < 0);
        float fl = l, fr = rr;
        if (eq) {
          if (lowShelf.on) { fl = lowShelf.run(fl, 0); fr = lowShelf.run(fr, 1); }
          if (highShelf.on) { fl = highShelf.run(fl, 0); fr = highShelf.run(fr, 1); }
        }
        fl *= balL;
        fr *= balR;
        if (fabsf(fl) > pkL) pkL = fabsf(fl);
        if (fabsf(fr) > pkR) pkR = fabsf(fr);
        sqL += fl * fl;
        sqR += fr * fr;
        if (play) {
          uint32_t sp = scopePos2++ & (ScopeLen - 1);
          scopeL[sp] = (int16_t)constrain((int32_t)fl, -32767, 32767);
          scopeR[sp] = (int16_t)constrain((int32_t)fr, -32767, 32767);
        }
        // Limiter: only where a boost would clip after the volume; at once down, back up within ~50 ms.
        float ol = fl * gainQ15 / 32768.0f, orr = fr * gainQ15 / 32768.0f;
        float op = fmaxf(fabsf(ol), fabsf(orr));
        if (op * limGain > 32000.0f) limGain = 32000.0f / op;
        else limGain += (1.0f - limGain) * 0.0005f;
        int32_t vl = constrain((int32_t)(ol * limGain), -32767, 32767);
        int32_t vr = constrain((int32_t)(orr * limGain), -32767, 32767);
        if (!stereo) vl = vr = (vl + vr) >> 1;
        if (toneCh) {
          // A quiet 1 kHz test tone, whatever the volume, on the chosen channel only.
          int16_t t = (int16_t)(toneAmp * sinf(2 * PI * 1000.0f * (tonePhase++ % rate) / rate));
          vl = (toneCh & 1) ? t : 0;
          vr = (toneCh & 2) ? t : 0;
        }
        if (alarm) vl = vr = beep ? smoke.sample(rate) : 0;
        float a = fabsf((abs(vl) > abs(vr) ? vl : vr) / 32768.0f);
        if (a > peak) peak = a;
        out[2 * i] = (int16_t)vl;
        out[2 * i + 1] = (int16_t)vr;
      }
      levelPeak = levelPeak * 0.9f + peak * 0.1f;
      blockL = pkL / 32768.0f;
      blockR = pkR / 32768.0f;
      rmsL = sqrtf(sqL / BlockFrames) / 32768.0f;
      rmsR = sqrtf(sqR / BlockFrames) / 32768.0f;
      if (!play) memset(scopeL, 0, sizeof scopeL), memset(scopeR, 0, sizeof scopeR);

      // Muted or in standby what plays is silence too: amp and line out go off.
      bool audible = play && (want || gainQ15);

      // PCM5102A line out: soft mute after 2 s of silence, like the amp.
      if (PIN_DAC_MUTE >= 0) {
        static bool dacOn = false;
        static uint32_t dacSilent = 0;
        if (audible || toneCh || beep) { dacSilent = 0; if (!dacOn) { digitalWrite(PIN_DAC_MUTE, HIGH); dacOn = true; } }
        else if (dacOn) {
          if (!dacSilent) dacSilent = now;
          else if (now - dacSilent > 2000) { digitalWrite(PIN_DAC_MUTE, LOW); dacOn = false; }
        }
      }
      // Amp off after 2 s of silence (no hiss), on before the first sound; off at once with "Speaker" off.
      // (Two amps in stereo have GPIO 7 not wired: then this changes nothing.)
      if (beep || (cfg.speaker && (audible || toneCh))) {
        silentSince = 0;
        if (!ampOn) ampSwitch(true);
      } else if (ampOn) {
        if (!cfg.speaker) ampSwitch(false);
        else if (!silentSince) silentSince = now;
        else if (now - silentSince > 2000) ampSwitch(false);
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
    // 32 bands, log spaced from about 50 Hz to 16 kHz; each band at least one bin of its own.
    static uint16_t e32[Bands32 + 1];
    if (!e32[Bands32]) {
      float lo = 50 / 93.75f, hi = 16000 / 93.75f;
      for (int i = 0; i <= Bands32; i++) e32[i] = (uint16_t)(lo * powf(hi / lo, i / (float)Bands32) + 0.5f);
      e32[0] = max<uint16_t>(1, e32[0]);
      for (int i = 1; i <= Bands32; i++) if (e32[i] <= e32[i - 1]) e32[i] = e32[i - 1] + 1;
    }
    for (int b = 0; b < Bands32; b++) {
      float m = 0;
      for (int k = e32[b]; k < e32[b + 1] && k < FftSize / 2; k++) {
        float v = sqrtf(re[k] * re[k] + im[k] * im[k]);
        if (v > m) m = v;
      }
      // Higher bands carry less energy in music: tilt them up a little (3 dB per octave).
      float db = 20.0f * log10f(m + 1e-6f) + 3.0f * log2f((e32[b] + 1) / 2.0f);
      float level = constrain((db + 42.0f) / 54.0f, 0.0f, 1.0f);
      bands32[b] = level > bands32[b] ? level : bands32[b] * 0.82f;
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
static Player audio;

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
