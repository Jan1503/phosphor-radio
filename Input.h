// Rotary encoder (e.g. KY-040: CLK, DT, SW to GND; + to 3V3).
//   turn            volume (faster turns take bigger steps)
//   press           play / pause (VKEY to verpixeld)
//   hold 0.7 s      mute on/off
//   press + turn    next / previous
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
  int32_t acc = 0;
  bool down = false, turnedWhileDown = false, holdDone = false;
  uint32_t downAt = 0, changeAt = 0, lastDetentAt = 0;

  void begin() {
    pinMode(PIN_ENC_A, INPUT_PULLUP);
    pinMode(PIN_ENC_B, INPUT_PULLUP);
    pinMode(PIN_ENC_SW, INPUT_PULLUP);
    g_encPrev = (uint8_t)((digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B));
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encIsr, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encIsr, CHANGE);
    // Its own task every 5 ms, above the display: the main loop waits on the web server now and then,
    // and the volume felt slow.
    xTaskCreatePinnedToCore([](void *self) {
      for (;;) { ((Input *)self)->loop(); vTaskDelay(pdMS_TO_TICKS(5)); }
    }, "input", 4096, this, 3, nullptr, 1);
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

    // Button with a 30 ms debounce.
    bool pressed = digitalRead(PIN_ENC_SW) == LOW;
    if (pressed != down && now - changeAt > 30) {
      changeAt = now;
      down = pressed;
      if (down) { downAt = now; turnedWhileDown = false; holdDone = false; }
      else if (!turnedWhileDown && !holdDone) {
        net.sendKey(1);                       // play / pause
        Serial.println("[enc] play/pause");
      }
    }
    if (down && !turnedWhileDown && !holdDone && now - downAt > 700) {
      holdDone = true;
      setOwnMute(!cfg.muted);
      Serial.printf("[enc] mute %s\n", cfg.muted ? "on" : "off");
    }

    if (!detents) return;
    if (down) {
      turnedWhileDown = true;
      net.sendKey(detents > 0 ? 4 : 3);       // next / previous
      Serial.printf("[enc] %s\n", detents > 0 ? "next" : "previous");
      return;
    }
    // Volume: 2 per detent, 4 when turned quickly.
    int step = now - lastDetentAt < 60 ? 4 : 2;
    lastDetentAt = now;
    setOwnVolume((int)cfg.volume + detents * step);
  }
};
static Input input;
