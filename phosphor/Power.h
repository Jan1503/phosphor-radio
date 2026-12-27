// Battery level, charger plugged in or not, and switching the whole board off (all optional parts).
//   BAT+ -47k- PIN_BAT -27k- GND      the cell's voltage (ADC1, so Wi-Fi does not disturb it)
//   VIN  -100k- PIN_VIN -150k- GND    high while a charger is plugged into the HW-775 (IP5306)
//   PIN_OFF -10k- base of a BC547     collector to the HW-775's button, emitter GND: "presses" that button;
//                                     two short presses within a second switch its 5 V off
// Without the divider (found out with the pin's own pull-down) nothing of this shows and nothing switches off.
//
// When the charger goes away the HW-775 changes over to the cell and its 5 V dip. The VFD draws the most of it,
// so the interrupt holds it in reset at once; the display task starts it anew when the 5 V are steady again.
#pragma once
#include "driver/rtc_io.h"

static volatile uint32_t g_glassDownAt = 0;   // the VFD is held in reset since then (0 = no)
static volatile bool g_glassGuard = false;    // a charger was plugged in for a while: unplugging counts
static volatile uint32_t g_unplugs = 0;

static void IRAM_ATTR unplugIsr() {
  if (!g_glassGuard) return;
  for (int i = 0; i < 20; i++) if ((REG_READ(GPIO_IN_REG) >> (PIN_VIN < 0 ? 0 : PIN_VIN)) & 1) return;   // a spike
  REG_WRITE(GPIO_OUT_W1TC_REG, 1u << PIN_VFD_RES);
  g_glassDownAt = millis() | 1;
  g_unplugs = g_unplugs + 1;
}

// The percentage shown, over a restart (not over a power cut).
RTC_NOINIT_ATTR static uint32_t g_pctMagic;
RTC_NOINIT_ATTR static int32_t g_pctKept;

struct Power {
  static constexpr float LowV = 3.48f, EmptyV = 3.30f, SmokeV = 3.10f;   // under load, on the cell
  bool fitted = false;            // the divider is there
  volatile bool valid = false;    // ... and gives a believable voltage
  volatile bool plugged = false;
  volatile float volts = 0;       // smoothed
  volatile float pinMv = 0;       // at the pin, smoothed
  volatile int pct = 0;
  volatile bool offWanted = false;
  volatile const char *leaving = nullptr;   // the last picture before the 5 V go
  float probeOpen = 0, probeLoaded = 0;     // mV at the pin, free and with the pull-down (for /status)
  uint32_t changedAt = 0;         // plugged in or out

  bool shows() const { return valid; }
  bool low() const { return valid && !plugged && volts < LowV; }

  void begin() {
    if (PIN_OFF >= 0) { digitalWrite(PIN_OFF, LOW); pinMode(PIN_OFF, OUTPUT); digitalWrite(PIN_OFF, LOW); }
    if (PIN_BAT < 0) return;
    analogSetAttenuation(ADC_6db);   // before the first reading, for all pins (this is the only one); up to 1.75 V
    pinMode(PIN_VIN, INPUT);
    probe();
    plugged = digitalRead(PIN_VIN);
    attachInterrupt(digitalPinToInterrupt(PIN_VIN), unplugIsr, FALLING);
  }

  void loop() {
    if (PIN_BAT < 0) return;
    uint32_t now = millis();
    if (offWanted) { offWanted = false; switchOff("Power off"); return; }
    if (now - at < 500) return;
    at = now;
    if (!fitted) {
      if (now - probedAt > 30000) probe();
      return;
    }
    float mv = readPin(), v = mv / 1000 * cfg.batFactor;

    // Plugged in or out: two equal readings in a row.
    bool in = digitalRead(PIN_VIN);
    if (in != plugged && in == lastIn) {
      if (valid && now - changedAt > 60000) before = volts;   // steady until now: the step tells the charger's share
      else before = 0;
      plugged = in;
      changedAt = now;
      settle = 6;                 // the voltage jumps with the charging current: start anew
      emptySince = 0;
      if (valid) {
        char t[32];
        snprintf(t, sizeof t, in ? "Charger plugged in" : "On battery, %d %%", pct);
        toast(t);
      }
      Serial.printf("[power] %s, %.2f V\n", in ? "charger" : "battery", v);
    }
    lastIn = in;
    g_glassGuard = valid && plugged && now - changedAt > 3000 && cfg.vfd;

    if (v < 2.8f || v > 4.45f) {  // a loose wire, no cell: say nothing and never switch off for it
      emptySince = 0;
      if (++bad >= 5) { valid = false; seen = 0; }
      return;
    }
    bad = 0;
    if (settle) { settle--; volts = v; pinMv = mv; }
    else { volts = volts + (v - volts) * 0.05f; pinMv = pinMv + (mv - pinMv) * 0.05f; }   // about 10 s
    if (before > 0 && now - changedAt > 45000) {
      float s = fabsf(volts - before);
      if (s > 0.05f && s < 0.5f) step = s;
      before = 0;
    }
    if (valid) follow(now);
    if (seen < 6) {
      if (++seen < 6) return;
      bool kept = g_pctMagic == PctMagic && g_pctKept >= 0 && g_pctKept <= 100;
      pct = kept ? (int)g_pctKept : (int)lroundf(target());
      g_pctMagic = PctMagic;
      g_pctKept = pct;
      stepAt = now;
      valid = true;
      return;
    }

    if (plugged || g_updateAt) { emptySince = 0; return; }
    if (volts < LowV && (!warnedAt || now - warnedAt > 5 * 60000u)) {
      warnedAt = now | 1;
      char t[32];
      snprintf(t, sizeof t, "Battery low, %d %%", pct);
      toast(t);
    }
    // Empty: a whole minute long, every single reading. With a smoke alarm on, the cell gives what it has.
    float limit = smoke.active() ? SmokeV : EmptyV;
    if (v >= limit) emptySince = 0;
    else if (!emptySince) emptySince = now | 1;
    else if (now - emptySince > 60000 && now > 120000 && (!failedAt || now - failedAt > 10 * 60000u))
      switchOff("Battery empty");
  }

  /** The factor of the divider from a voltage measured at the cell. false: not believable. */
  bool calibrate(float measured) {
    if (!valid || pinMv < 500) return false;
    float f = measured * 1000 / pinMv;
    if (f < 2.45f || f > 3.05f) return false;   // 2.74 and 10 %
    cfg.batFactor = f;
    volts = measured;
    pct = (int)lroundf(target());
    g_pctKept = pct;
    return true;
  }

private:
  uint32_t at = 0, probedAt = 0, emptySince = 0, warnedAt = 0, failedAt = 0;
  int bad = 0, seen = 0, settle = 6;
  bool lastIn = false;
  static const uint32_t PctMagic = 0x50435431;
  static constexpr float TopV = 4.10f;   // from here on the charger holds the voltage and the current falls
  float step = 0.25f;                    // volts between charging and running on the cell (measured at each change)
  float before = 0;
  uint32_t stepAt = 0;

  /** What the voltage says: on the charger without the share its current adds. */
  float target() const { return percent(plugged ? volts - step : volts); }

  /**
   * The percentage goes one way, up on the charger and down on the cell, one step in 10 s at most; against that
   * only when it is 5 off. Plugging in or out does not move it. Near full the voltage stands still: then it is
   * the time that counts, a step in 3 minutes.
   */
  void follow(uint32_t now) {
    if (now - changedAt < 60000 && changedAt) return;   // the voltage still settles
    float d = target() - pct;
    int s = 0;
    uint32_t every = 10000;
    if (plugged && volts >= TopV) { s = 1; every = d >= 1 ? 10000 : 180000; }
    else if (plugged) s = d >= 1 ? 1 : d <= -5 ? -1 : 0;
    else s = d <= -1 ? -1 : d >= 5 ? 1 : 0;
    if (!s || now - stepAt < every) return;
    stepAt = now;
    pct = constrain(pct + s, 0, 100);
    g_pctKept = pct;
  }

  static float readPin() {
    uint32_t sum = 0;
    for (int i = 0; i < 32; i++) sum += analogReadMilliVolts(PIN_BAT);
    return sum / 32.0f;
  }

  /** The pull-down takes a free pin to 0, the divider (17k) only down to about half (measured: 54 %). */
  void probe() {
    probedAt = millis();
    float open = readPin();
    gpio_pulldown_en((gpio_num_t)PIN_BAT);
    rtc_gpio_pulldown_en((gpio_num_t)PIN_BAT);   // the ADC has the pin on its RTC side: that pull counts
    delay(3);
    float loaded = readPin();
    gpio_pulldown_dis((gpio_num_t)PIN_BAT);
    rtc_gpio_pulldown_dis((gpio_num_t)PIN_BAT);
    delay(3);
    probeOpen = open;
    probeLoaded = loaded;
    fitted = open > 900 && loaded > open * 0.25f && loaded < open * 0.92f;
    Serial.printf("[power] pin %.0f mV, with pull-down %.0f mV: %s\n", open, loaded, fitted ? "battery divider" : "nothing there");
  }

  /** A Li-ion cell at about a quarter of its capacity per hour, as Phosphor draws it. */
  static float percent(float v) {
    static const float V[] = {3.30f, 3.40f, 3.48f, 3.57f, 3.63f, 3.67f, 3.71f, 3.77f, 3.84f, 3.92f, 4.02f, 4.15f};
    static const float P[] = {0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
    if (v <= V[0]) return 0;
    for (int i = 1; i < 12; i++) if (v < V[i]) return P[i - 1] + (P[i] - P[i - 1]) * (v - V[i - 1]) / (V[i] - V[i - 1]);
    return 100;
  }

  void press() { digitalWrite(PIN_OFF, HIGH); delay(150); digitalWrite(PIN_OFF, LOW); }

  /** Two short presses on the HW-775's button. Comes back only if they did not work. */
  void switchOff(const char *why) {
    Serial.printf("[power] %s, %.2f V\n", why, (float)volts);
    if (g_saveDue) { g_saveDue = 0; saveSettings(); }
    leaving = why;
    if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
    delay(2500);
    for (int i = 0; i < 2; i++) {
      press();
      delay(200);
      press();
      delay(4000);
    }
    leaving = nullptr;
    failedAt = millis() | 1;
    emptySince = 0;
    toast("Did not switch off");
  }
};
static Power power;
