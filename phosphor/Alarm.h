// The board's own alarm clock, sleep timer and standby (no verpixeld needed; the time comes from NTP).
//
//   Two alarms: time, days (every day, Mon-Fri, Sat-Sun, once), what wakes (the station that played last,
//   a favorite, the music folder that played last, or a beep), volume. The sound fades in over 60 s and the display gets brighter with it.
//   While it rings: click = snooze 9 minutes, hold = alarm off (the radio keeps playing), turn = volume
//   (and the alarm counts as heard). Unheard, it stops after 60 minutes and the board goes to standby.
//   If the station does not play within 20 s (no Wi-Fi, station gone) it beeps instead: an alarm must ring.
//
//   Sleep timer: off, 15, 30, 60, 90 minutes; over its last 5 minutes the sound fades out, slowly, then
//   standby (a track stops where it was and goes on from there).
//
//   Standby (hold the knob 3 s, or the sleep timer, or "Standby" in Setup): the radio stops, the output is
//   muted (the amp and the line out go quiet), the display shows a dim clock with the date and the next
//   alarm. A click wakes it; the radio plays again if it played before.
#pragma once

static const int AlarmCount = 2;
static const int8_t AlarmLast = -1, AlarmBeep = -2, AlarmMusic = -3;   // the last station, a beep, the last music
enum AlarmDays : uint8_t { D_EVERY = 0, D_WEEKDAYS = 1, D_WEEKEND = 2, D_ONCE = 3 };
static const char *const DayNames[4] = {"Every day", "Mon-Fri", "Sat-Sun", "Once"};

struct AlarmSet {
  bool on = false;
  uint16_t minute = 7 * 60;   // minute of the day
  uint8_t days = D_WEEKDAYS;
  int8_t station = AlarmLast; // favorite index, AlarmLast, AlarmBeep or AlarmMusic
  uint8_t volume = 35;
};

struct AlarmClock {
  AlarmSet set[AlarmCount];
  volatile bool ringing = false;
  int ringingIdx = -1;
  uint32_t ringStart = 0, snoozeUntil = 0;
  int snoozeIdx = -1;
  bool beeping = false;
  int lastMinuteChecked = -1;
  // sleep timer
  uint32_t sleepEnd = 0;       // millis(), 0 = off
  uint16_t sleepMin = 0;       // as chosen, for the menu
  bool fadingOut = false;
  // standby
  bool radioWasPlaying = false;

  void load() {
    Preferences p;
    p.begin("alarm", true);
    if (p.getBytesLength("set") == sizeof set) p.getBytes("set", set, sizeof set);
    p.end();
  }
  void save() {
    Preferences p;
    p.begin("alarm", false);
    p.putBytes("set", set, sizeof set);
    p.end();
  }

  static bool dayMatches(uint8_t days, int wday) {   // wday: 0 Sunday .. 6 Saturday
    switch (days) {
      case D_WEEKDAYS: return wday >= 1 && wday <= 5;
      case D_WEEKEND: return wday == 0 || wday == 6;
      default: return true;
    }
  }

  /** "07:00 Mon-Fri" or "off". */
  void describe(int i, char *out, size_t n) const {
    const AlarmSet &a = set[i];
    if (!a.on) { snprintf(out, n, "off"); return; }
    snprintf(out, n, "%02d:%02d %s", a.minute / 60, a.minute % 60, a.days == D_EVERY ? "daily" : DayNames[a.days]);
  }

  /** The next alarm as "07:00" (for the standby clock), or "" when none is on. */
  void nextText(char *out, size_t n) const {
    struct tm t;
    out[0] = 0;
    if (!localTm(t)) return;
    int nowMin = t.tm_hour * 60 + t.tm_min, best = 100000, bestMin = -1;
    if (snoozeIdx >= 0 && snoozeUntil) {   // snoozed: when it rings again
      int left = max<int32_t>(0, (int32_t)(snoozeUntil - millis())) / 60000 + 1;
      best = left;
      bestMin = (nowMin + left) % 1440;
    }
    for (int i = 0; i < AlarmCount; i++) {
      const AlarmSet &a = set[i];
      if (!a.on) continue;
      for (int d = 0; d < 8; d++) {
        int wday = (t.tm_wday + d) % 7;
        if (a.days != D_ONCE && !dayMatches(a.days, wday)) continue;
        int at = d * 1440 + a.minute;
        if (at <= nowMin) continue;
        if (at - nowMin < best) { best = at - nowMin; bestMin = a.minute; }
        break;
      }
    }
    if (bestMin >= 0) snprintf(out, n, "%02d:%02d", bestMin / 60, bestMin % 60);
  }

  // ---- standby ----

  void enterStandby() {
    if (g_standby) return;
    if (ringing) stopRinging(false);
    if (airplay.active || airplay.parked) airplay.kick = true;   // the phone is let go
    radioWasPlaying = radio.source == SRC_RADIO && radio.playing;
    if (radioWasPlaying) radio.stop();
    sleepEnd = 0;
    sleepMin = 0;
    fadingOut = false;
    g_volOverride = -1;
    g_standby = true;
    Serial.println("[standby] on");
  }
  void wake() {
    if (!g_standby) return;
    g_standby = false;
    if (radioWasPlaying && radio.music && music.hasNow) music.again();   // on where it stopped
    else if (radioWasPlaying && radio.url[0]) radio.play(radio.station, radio.url);
    radioWasPlaying = false;
    Serial.println("[standby] off");
  }

  // ---- sleep timer ----

  /** Steps off, 15, 30, 60, 90 minutes (the menu's click). */
  void stepSleep() {
    static const uint16_t Steps[] = {0, 15, 30, 60, 90};
    int i = 0;
    while (i < 5 && Steps[i] != sleepMin) i++;
    sleepMin = Steps[(i + 1) % 5];
    sleepEnd = sleepMin ? millis() + sleepMin * 60000u : 0;
    if (!sleepEnd && fadingOut) { fadingOut = false; g_volOverride = -1; }
  }
  /** Minutes left, for the menu. */
  int sleepLeft() const {
    if (!sleepEnd) return 0;
    int32_t ms = (int32_t)(sleepEnd - millis());
    return ms > 0 ? (ms + 59999) / 60000 : 0;
  }

  // ---- ringing ----

  void ring(int idx) {
    const AlarmSet &a = set[idx];
    Serial.printf("[alarm] %d rings %02d:%02d\n", idx + 1, a.minute / 60, a.minute % 60);
    if (g_standby) { g_standby = false; radioWasPlaying = false; }
    ringing = true;
    ringingIdx = idx;
    ringStart = millis();
    beeping = a.station == AlarmBeep || !radio.available;
    g_volOverride = 0;
    if (!beeping) {
      if (a.station >= 0 && a.station < radio.favCount) radio.playFav(a.station);
      else if (a.station == AlarmMusic && music.alarmPlay()) {}
      else if (radio.playLastStation()) {}
      else if (radio.favCount) radio.playFav(0);
      else beeping = true;
    }
    if (a.days == D_ONCE) { set[idx].on = false; save(); }
    if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
  }

  void snooze() {
    if (!ringing) return;
    snoozeIdx = ringingIdx;
    snoozeUntil = millis() + 9 * 60000u;
    stopRinging(true);
    enterStandby();
    radioWasPlaying = false;
    toast("Snooze 9 min");
  }

  /** keepPlaying: the alarm is heard, the radio goes on at the alarm's volume. */
  void stopRinging(bool snoozed) {
    if (!ringing) return;
    uint8_t v = g_volOverride >= 0 ? (uint8_t)g_volOverride : cfg.volume;
    ringing = false;
    beeping = false;
    if (!snoozed) { cfg.volume = max<uint8_t>(v, 5); snoozeIdx = -1; snoozeUntil = 0; }
    g_volOverride = -1;
    ringingIdx = -1;
  }

  /** The knob while it rings. true = the event is used up. */
  bool onEvent(Ev e, int d) {
    if (!ringing) return false;
    switch (e) {
      case Ev::Click: case Ev::Double: snooze(); return true;
      case Ev::Hold: case Ev::LongHold: stopRinging(false); toast("Alarm off"); return true;
      case Ev::Turn: case Ev::PressTurn: {
        int v = (g_volOverride >= 0 ? g_volOverride : cfg.volume) + d * 2;
        stopRinging(false);
        setOwnVolume(v);
        return true;
      }
    }
    return false;
  }

  /** From loop(), every turn. */
  void loop() {
    uint32_t now = millis();
    struct tm t;
    bool haveTime = localTm(t);

    // An alarm time reached (checked once a minute; also when the board was off at second 0).
    if (haveTime) {
      int minute = t.tm_hour * 60 + t.tm_min;
      if (minute != lastMinuteChecked) {
        lastMinuteChecked = minute;
        for (int i = 0; i < AlarmCount && !ringing; i++) {
          const AlarmSet &a = set[i];
          if (a.on && a.minute == minute && dayMatches(a.days, t.tm_wday)) ring(i);
        }
      }
    }
    if (snoozeIdx >= 0 && snoozeUntil && (int32_t)(now - snoozeUntil) >= 0 && !ringing) {
      int i = snoozeIdx;
      snoozeIdx = -1;
      snoozeUntil = 0;
      ring(i);
    }

    if (ringing) {
      const AlarmSet &a = set[ringingIdx];
      uint32_t t0 = now - ringStart;
      // Fade in over 60 s.
      g_volOverride = (int16_t)min<uint32_t>(a.volume, a.volume * t0 / 60000 + 2);
      // No sound from the station after 20 s: beep instead.
      if (!beeping && t0 > 20000 && !(radio.source == SRC_RADIO && audio.live)) {
        Serial.println("[alarm] station silent, beeping");
        beeping = true;
        radio.stop();
      }
      // Beep: 1 kHz for 0.6 s every 2 s on both channels, getting louder (the tone ignores the volume).
      if (beeping && (now / 250) % 8 < 1 && (int32_t)(now - audio.toneUntil) >= 0) {
        audio.toneAmp = min(16000.0f, 3000.0f + t0 / 10.0f);
        audio.toneChannel = 3;
        audio.toneUntil = now + 600;
      }
      if (t0 > 60 * 60000u) {   // an hour unheard
        stopRinging(false);
        enterStandby();
      }
    }

    // Sleep timer: fade out over the last 5 minutes (the volume steps are already a curve of the ear),
    // then standby.
    if (sleepEnd && !g_standby) {
      static const int32_t Fade = 5 * 60000;
      int32_t left = (int32_t)(sleepEnd - now);
      if (left <= 0) {
        enterStandby();
        toast("Good night");
      } else if (left < Fade) {
        fadingOut = true;
        g_volOverride = (int16_t)((cfg.volume * (int64_t)left + Fade - 1) / Fade);
      }
    }
  }
};
static AlarmClock alarmClock;
