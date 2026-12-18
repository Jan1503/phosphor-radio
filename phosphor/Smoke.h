// Smoke alarm from Home Assistant, by way of verpixeld ('VALR', about once a second while it lasts, and as
// "none" otherwise). It goes over everything: radio, AirPlay, verpixeld, the menu, the alarm clock, standby,
// mute and "Speaker" off. The display says where, at full brightness; the speaker beeps at a fixed level.
//   click = beeps off (the picture stays, the music stays silent)
//   hold  = after that: back to normal here, until there is a new alarm
// It ends when the detectors are clear, or when verpixeld has said nothing for 15 s.
// This board is an extra: the detectors themselves are the alarm.
#pragma once

struct SmokeAlarm {
  static const uint32_t StaleMs = 15000;
  static const uint8_t KindSmoke = 2, FlagQuiet = 0x80;   // quiet: a test without sound

  char text[100] = "";               // "Smoke · Kitchen, Hall" (UTF-8), under hostMux
  uint32_t id = 0, at = 0;           // of the last VALR with smoke
  volatile bool on = false, silenced = false, dismissed = false, quiet = false;
  volatile uint32_t dismissedAt = 0;

  /** Something burns (and nobody sent it away here). */
  bool active() const { return on && !dismissed && millis() - at < StaleMs; }
  bool beeping() const { return active() && !silenced && !quiet; }

  /** 'VALR': id u32, kind u8 (0 none, 1 doorbell, 2 smoke), flags u8, text. From the UDP task. */
  void take(const uint8_t *d, size_t n) {
    if (n < 10) return;
    uint32_t now = millis();
    if (d[8] != KindSmoke) { on = false; return; }   // the doorbell is for the panels with a big screen
    uint32_t newId;
    memcpy(&newId, d + 4, 4);
    size_t len = min<size_t>(n - 10, sizeof text - 1);
    bool fresh = !on || newId != id || now - at >= StaleMs;
    portENTER_CRITICAL(&hostMux);
    memcpy(text, d + 10, len);
    text[len] = 0;
    portEXIT_CRITICAL(&hostMux);
    id = newId;
    at = now;
    quiet = d[9] & FlagQuiet;
    if (fresh) {
      silenced = dismissed = false;
      on = true;
      if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
    }
  }

  /** The knob. true = used up by the alarm. */
  bool onEvent(Ev e) {
    // The hold that sent the alarm away goes on to a long hold: not standby.
    if (e == Ev::LongHold && dismissedAt && millis() - dismissedAt < 5000) return true;
    if (!active()) return false;
    if (e == Ev::Click || e == Ev::Double) silenced = true;
    else if (e == Ev::Hold && silenced) { dismissedAt = millis(); dismissed = true; }
    return true;
  }

  // ---- the beeps (player task only): three of 0.42 s, every 3 s, as on the other panels ----
  uint32_t pos = 0;
  float phase = 0;

  void restart() { pos = 0; phase = 0; }

  int16_t sample(uint32_t rate) {
    uint32_t t = pos++;
    if (pos >= rate * 3) pos = 0;
    uint32_t step = rate * 6 / 10, len = rate * 42 / 100, ramp = rate / 200;
    uint32_t k = t % step;
    if (t >= step * 3 || k >= len) return 0;
    phase += 2900.0f / rate;
    if (phase >= 1) phase -= 1;
    float a = k < ramp ? (float)k / ramp : len - k < ramp ? (float)(len - k) / ramp : 1;   // no clicks
    return (int16_t)(26000.0f * a * sinf(2 * PI * phase));
  }
};
static SmokeAlarm smoke;
