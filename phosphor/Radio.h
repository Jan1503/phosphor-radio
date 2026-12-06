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

struct Radio {
#if HAS_RADIO
  ::Audio *dec = nullptr;
#endif
  bool available = false;          // PSRAM: the decoder's buffers live there
  volatile uint8_t source = SRC_VERPIXELD;
  volatile bool playing = false;   // a station is chosen and should play (it may be connecting)
  volatile bool connecting = false;
  char station[StNameLen] = "";    // the chosen station's name (or the stream's own when it has none)
  char url[StUrlLen] = "";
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
  uint32_t trackDur = 0;               // the server's length (s), until the decoder knows its own
  volatile uint32_t posS = 0, durS = 0;
  void (*trackEnd)() = nullptr;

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
  enum CmdKind : uint8_t { C_PLAY, C_STOP, C_BROWSE, C_TRACK, C_PAUSE };
  struct Cmd {
    uint8_t kind;
    char name[StNameLen];
    char url[StUrlLen];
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
  void playTrack(const char *album, const char *u, const char *title, uint32_t dur) {
    if (!available) return;
    snprintf(nextTitle, sizeof nextTitle, "%s", title);
    trackDur = dur;
    source = SRC_RADIO;
    playing = true;
    music = true;
    paused = false;
    send(C_TRACK, album, u);
  }
  /** Pause or go on (a track only; a station would fall behind its stream). */
  void pause() { if (music && playing) send(C_PAUSE); }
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
    queue = xQueueCreate(6, sizeof(Cmd));
    // 12 KB: HTTPS (mbedTLS) runs in here when a station is on https.
    // The network side (HTTP, TLS) on CPU 0 with Wi-Fi; the decoder runs on CPU 1 (run()).
    xTaskCreatePinnedToCore(task, "radio", 12288, this, 2, nullptr, 0);
  }

#if HAS_RADIO
  static void task(void *arg) { ((Radio *)arg)->run(); }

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
    for (;;) {
      Cmd c;
      if (xQueueReceive(queue, &c, 0) == pdTRUE) handle(c);
      if (dec->isRunning()) dec->loop();
      watch();
      if (dec->isRunning()) {
        snprintf(codec, sizeof codec, "%s", dec->getCodecname());
        bitrate = dec->getBitRate() / 1000;
        if (music) {
          posS = dec->getAudioCurrentTime();
          uint32_t d = dec->getAudioFileDuration();
          if (d) durS = d;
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
    }
  }

  void halt() {
    audio.pushAbort = true;
    dec->stopSong();
    audio.pushAbort = false;
    connecting = false;
    paused = false;
    streamTitle[0] = 0;
    codec[0] = 0;
    bitrate = 0;
    if (source == SRC_VERPIXELD) audio.switchSource(false, SampleRate);
  }

  void connect(const char *name, const char *u, bool track = false) {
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
      posS = 0;
      durS = trackDur;
    } else {
      saveLast();
      pushRecent(station, url);
    }
    Serial.printf("[radio] %s %s\n", station, url);
    if (!dec->connecttohost(url)) {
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
    char n[StNameLen], u[StUrlLen];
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
  /** After a start: the radio again if it played when the board went off. */
  void resume() {
    if (!available) return;
    Preferences p;
    p.begin("radio", true);
    uint8_t src = p.getUChar("src", SRC_VERPIXELD);
    String n = p.getString("lastName", ""), u = p.getString("lastUrl", "");
    p.end();
    if (src != SRC_RADIO || !u.length()) return;
    // After a crash or a watchdog the station may be the cause: keep it chosen but stopped, or a station
    // that breaks the decoder would restart the board for ever.
    esp_reset_reason_t why = esp_reset_reason();
    if (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT) {
      source = SRC_RADIO;
      playing = false;
      snprintf(station, sizeof station, "%s", n.c_str());
      snprintf(url, sizeof url, "%s", u.c_str());
      refreshFavIndex();
      snprintf(error, sizeof error, "stopped after a %s", resetReason());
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
  if (radio.source != SRC_RADIO || !radio.playing) return;
  uint32_t sr = radio.dec ? radio.dec->getSampleRate() : 44100;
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
  if (strstr(info, "rror") || strstr(info, "failed") || strstr(info, "timeout")) {
    snprintf(radio.error, sizeof radio.error, "%s", info);
    Serial.printf("[radio] %s\n", info);
  }
}

void audio_eof_stream(const char *info) { Serial.printf("[radio] stream ended %s\n", info); }
#endif
