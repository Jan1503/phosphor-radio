// The songs played lately: what the radio's stations name (ICY title) and what AirPlay phones send, the
// newest first, with the time. For "what was that song?": Radio -> Songs in the menu, and the web page.
// In RAM only (40 songs); a restart forgets them.
#pragma once

struct SongEntry {
  char time[6];            // "07:41", "" while the clock is not known
  char title[100];
  char from[40];           // the station, or "AirPlay"
};

struct SongHistory {
  static const int Max = 40;
  SongEntry *e = nullptr;  // PSRAM if there is some
  int count = 0, next = 0, size = 0;
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

  void begin() {
    e = (SongEntry *)heap_caps_calloc(Max, sizeof(SongEntry), MALLOC_CAP_SPIRAM);
    size = e ? Max : 0;
    if (!e && (e = (SongEntry *)calloc(8, sizeof(SongEntry)))) size = 8;   // no PSRAM: a short list
  }
  int cap() const { return size; }

  /** A new song; the same one again (a station repeats its title) is not added twice. */
  void add(const char *title, const char *from) {
    if (!e || !title || !title[0]) return;
    if (!strcmp(title, from)) return;              // some stations send only their own name
    int c = cap();
    portENTER_CRITICAL(&mux);
    if (count) {
      const SongEntry &last = e[(next - 1 + c) % c];
      if (!strcmp(last.title, title)) { portEXIT_CRITICAL(&mux); return; }
    }
    portEXIT_CRITICAL(&mux);
    SongEntry s;
    struct tm t;
    if (localTm(t)) snprintf(s.time, sizeof s.time, "%02d:%02d", t.tm_hour, t.tm_min);
    else s.time[0] = 0;
    snprintf(s.title, sizeof s.title, "%s", title);
    snprintf(s.from, sizeof s.from, "%s", from);
    portENTER_CRITICAL(&mux);
    e[next] = s;
    next = (next + 1) % c;
    if (count < c) count++;
    portEXIT_CRITICAL(&mux);
  }

  /** The i-th newest (0 = the latest). */
  bool get(int i, SongEntry &out) {
    if (!e || i < 0 || i >= count) return false;
    int c = cap();
    portENTER_CRITICAL(&mux);
    out = e[(next - 1 - i + 2 * c) % c];
    portEXIT_CRITICAL(&mux);
    return true;
  }
};
static SongHistory songs;
