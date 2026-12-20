// Rotary encoder (e.g. KY-040: CLK, DT, SW to GND; + to 3V3). It only turns turns and presses into gestures:
// turn, click, double click, hold (0.6 s), long hold (3 s), press + turn. What they do is in Menu.h (uiEvent).
// Encoders differ in transitions per detent: "enc 4" (most) or "enc 2" on the serial console or the web page;
// "enc 4 r" if the direction is the wrong way round.
#pragma once

static portMUX_TYPE encMux = portMUX_INITIALIZER_UNLOCKED;
static volatile int32_t g_encRaw = 0;
static volatile uint8_t g_encPrev = 0;

static void IRAM_ATTR encIsr() {
  static const int8_t table[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
  uint8_t cur = (uint8_t)((digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B));
  portENTER_CRITICAL_ISR(&encMux);
  g_encRaw += table[(g_encPrev << 2) | cur];
  g_encPrev = cur;
  portEXIT_CRITICAL_ISR(&encMux);
}

struct Input {
  static const uint32_t HoldMs = 600;      // press this long: the menu (or back in the menu)
  static const uint32_t DoubleMs = 300;    // a second click within this: double click
  static const uint32_t LongMs = 3000;     // held this long: standby

  int32_t acc = 0;
  bool down = false, turned = false, held = false, longHeld = false, clickPending = false;
  bool waitUp = false;                     // pressed since the start (Wi-Fi set-up): counts only after letting go
  uint32_t downAt = 0, changeAt = 0, clickAt = 0;

  void begin() {
    pinMode(PIN_ENC_A, INPUT_PULLUP);
    pinMode(PIN_ENC_B, INPUT_PULLUP);
    pinMode(PIN_ENC_SW, INPUT_PULLUP);
    delayMicroseconds(50);
    waitUp = digitalRead(PIN_ENC_SW) == LOW;
    g_encPrev = (uint8_t)((digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B));
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encIsr, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encIsr, CHANGE);
    // Its own task every 5 ms, above the display: the main loop waits on the web server now and then.
    xTaskCreatePinnedToCore([](void *self) {
      for (;;) { ((Input *)self)->loop(); vTaskDelay(pdMS_TO_TICKS(5)); }
    }, "input", 6144, this, 3, nullptr, 1);
  }

  void loop() {
    uint32_t now = millis();
    portENTER_CRITICAL(&encMux);
    acc += g_encRaw;
    g_encRaw = 0;
    portEXIT_CRITICAL(&encMux);
    int steps = max<int>(1, cfg.encSteps);
    int detents = acc / steps;
    acc -= detents * steps;
    if (cfg.encReverse) detents = -detents;

    // Button with a 25 ms debounce.
    bool pressed = digitalRead(PIN_ENC_SW) == LOW;
    if (waitUp) { waitUp = pressed; changeAt = now; return; }
    if (pressed != down && now - changeAt > 25) {
      changeAt = now;
      down = pressed;
      if (down) {
        downAt = now;
        turned = held = longHeld = false;
      } else if (!turned && !held) {
        // In the menu a click counts at once; on the main screen it waits for a possible second one.
        if (menu.open) uiEvent(Ev::Click, 0);
        else if (clickPending && now - clickAt < DoubleMs) { clickPending = false; uiEvent(Ev::Double, 0); }
        else { clickPending = true; clickAt = now; }
      }
    }
    if (clickPending && !down && now - clickAt >= DoubleMs) {
      clickPending = false;
      uiEvent(Ev::Click, 0);
    }
    if (down && !turned && !held && now - downAt > HoldMs) {
      held = true;
      clickPending = false;
      uiEvent(Ev::Hold, 0);
    }
    if (down && held && !longHeld && !turned && now - downAt > LongMs) {
      longHeld = true;
      uiEvent(Ev::LongHold, 0);
    }
    if (!detents) return;
    if (down) {
      turned = true;
      uiEvent(Ev::PressTurn, detents);
    } else {
      uiEvent(Ev::Turn, detents);
    }
  }
};
static Input input;
