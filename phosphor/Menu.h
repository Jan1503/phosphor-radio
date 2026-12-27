// The menu on the VFD, driven by the rotary encoder.
//
//   Main screen:  turn = volume, click = play/pause (radio: stop/play), double click = mute,
//                 press + turn = next/previous (radio: favorite), hold = menu, hold 3 s = standby;
//                 a track paused: turn = where it goes on (10 s a detent, 60 s turned fast), click = on
//   Standby:      click = on
//   Alarm rings:  click = snooze, hold = alarm off, turn = volume
//   Menu:         a carousel of big symbols on top (Radio, verpixeld, Alarm, Sound, Display, Setup): turn
//                 slides it, click opens; below it lists: turn = choose, click = open / switch / start,
//                 hold = back (out of the menu from the carousel). Values (bass, alarm time, ...) are edited
//                 in place: click, turn, click again. It closes after 15 s without input (search: 40 s).
//   Search:       a letter wheel as on old hi-fi tuners: turn = letter, click = take it, hold = back;
//                 DEL deletes the last letter, OK opens the stations found. The board searches
//                 radio-browser.info by itself a moment after the last letter; the first hit shows below.
//
// verpixeld's lists (favorites, radio, wall layouts), wall, its sleep timer and alarm, shuffle and repeat
// come from verpixeld (VLST/VLSX, VSET) and go back as panel keys (VKEY), as on the 3.5" board. Radio,
// the board's alarm, sound and display settings are the board's own.
#pragma once

// ---- short messages on top of everything ----
static char g_toastText[48];
static volatile uint32_t g_toastUntil = 0;

static void toast(const char *text) {
  snprintf(g_toastText, sizeof g_toastText, "%s", text);
  g_toastUntil = millis() + 1800;
  if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
}

static void drawToast(uint32_t now) {
  if ((int32_t)(now - g_toastUntil) >= 0) return;
  U8G2 &g = vfd.g;
  g.setFont(u8g2_font_6x10_tf);
  int w = min(124, g.getUTF8Width(g_toastText) + 12);
  int x = (128 - w) / 2;
  g.setDrawColor(0);
  g.drawBox(x, 22, w, 20);
  g.setDrawColor(1);
  g.drawRFrame(x, 22, w, 20, 3);
  g.setClipWindow(x + 2, 22, x + w - 2, 42);
  g.drawUTF8(x + 6, 36, g_toastText);
  g.setMaxClipWindow();
}

// ---- the menu model ----
enum Kind : uint8_t { K_SUB, K_LIST, K_TOGGLE, K_VALUE, K_ACTION, K_TEXT, K_STATION, K_MUSIC };
enum Scr : uint8_t {
  S_TOP,                                                         // the carousel
  S_RADIOM, S_RFAVS, S_RRECENT, S_RGENRES, S_RFOUND, S_RSEARCH, S_SONGS,  // the board's radio
  S_VPX, S_FAVS, S_RADIO, S_WALL, S_LAYOUTS, S_VALARM, S_PLAYBACK, // verpixeld
  S_ALARMS, S_ALARMX,                                            // the board's alarms
  S_SOUND, S_DISPLAY, S_SETUP, S_WIFI,
  S_MUSIC,                                                       // the music library (DLNA)
  S_MWHAT                                                        // after the letters: artists, albums or tracks
};
enum Id : uint8_t {
  I_NONE, I_WALLON, I_VIS, I_WALLBRIGHT, I_VSLEEP, I_ALARMON, I_ALARMTIME, I_SHUFFLE, I_REPEAT, I_REMEMBER,
  I_BASS, I_BASSF, I_TREBLE, I_BALANCE, I_STEREO, I_SPEAKER, I_TONEL, I_TONER, I_VFDB, I_VIEW, I_ANIM, I_ANIMAFTER, I_IDLE, I_ENTRY,
  I_RPLAY, I_RSAVE, I_RREMOVE, I_RTOP, I_RGENRE, I_TOVPX, I_SLEEP,
  I_A_ON, I_A_TIME, I_A_DAYS, I_A_STATION, I_A_VOL, I_A_TEST, I_SCENEMIN, I_NIGHT, I_LOGOS, I_STANDBY, I_RESTART,
  I_MALL, I_MSHUF, I_MMORE, I_MLESS, I_MSEARCH, I_MSERVER, I_MSHUFFLE, I_MFIND, I_MPODS, I_MTIDAL, I_SIGNIN, I_NET, I_NETSETUP, I_MKIND, I_FESTIVE, I_OFF
};

struct MItem {
  char label[NameLen];
  char value[24];
  uint8_t kind, id, target;
  int16_t index;
};

static const int MaxItems = ListMax + 4;
static_assert(ListMax >= FavMax && ListMax >= FoundMax, "menu too small for the station lists");
static MItem g_items[MaxItems];
static int g_itemCount = 0;
static const char *g_title = "";
static const int Rows = 4;

// The carousel: what it shows and where a click goes.
enum Icon : uint8_t { IC_RADIO, IC_MUSIC, IC_VPX, IC_ALARM, IC_SOUND, IC_DISPLAY, IC_SETUP };
struct TopEntry { const char *label; uint8_t screen, icon; };
static const TopEntry TopAll[] = {{"Radio", S_RADIOM, IC_RADIO}, {"Music", S_MUSIC, IC_MUSIC}, {"verpixeld", S_VPX, IC_VPX},
                                  {"Alarm", S_ALARMS, IC_ALARM}, {"Sound", S_SOUND, IC_SOUND},
                                  {"Display", S_DISPLAY, IC_DISPLAY}, {"Setup", S_SETUP, IC_SETUP}};
// Radio and Music need the PSRAM: without it the carousel starts at verpixeld.
static const TopEntry *topEntry(int i) { return &TopAll[radio.available ? i : i + 2]; }
static int topCount() { return radio.available ? 7 : 5; }

// The letter wheel: OK, DEL, space, letters, digits, a few signs.
static const char WheelChars[] = "\x01\x02 ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789&-.'";
static const int WheelCount = sizeof WheelChars - 1;
static const char WH_OK = 1, WH_DEL = 2;

struct Menu {
  volatile bool open = false;
  uint8_t screen = S_TOP;
  int sel = 0, top = 0;
  bool editing = false;
  uint32_t lastInput = 0, selSince = 0, lastTurn = 0;
  uint8_t stack[6];
  int stackSel[6];
  int depth = 0;
  int pendingAlarm = -1;      // a time while editing, minutes of the day
  int pendingWall = -1;       // wall brightness while editing, percent
  int alarmIdx = 0;           // which alarm S_ALARMX shows
  float carPos = 0;           // carousel position, glides to sel
  // letter wheel
  char query[24] = "";
  int wheel = 3;              // 'A'
  float wheelPos = 3;
  uint32_t queryAt = 0;       // last letter (search a moment later), 0 = nothing new
  bool wheelMusic = false;    // the wheel searches the music (OK searches), not the stations
  SemaphoreHandle_t lock = nullptr;
};
static Menu menu;
static bool menuIsOpen() { return menu.open; }

static void add(uint8_t kind, uint8_t id, const char *label, const char *value = "", uint8_t target = 0,
                int16_t index = -1) {
  if (g_itemCount >= MaxItems) return;
  MItem &it = g_items[g_itemCount++];
  snprintf(it.label, sizeof it.label, "%s", label);
  snprintf(it.value, sizeof it.value, "%s", value);
  it.kind = kind;
  it.id = id;
  it.target = target;
  it.index = index;
}

static const char *onOff(bool on) { return on ? "on" : "off"; }

static bool haveTime() { struct tm t; return localTm(t); }

static void hhmm(char *out, size_t n, int minutes) {
  if (minutes < 0 || minutes >= 1440) snprintf(out, n, "--:--");
  else snprintf(out, n, "%02d:%02d", minutes / 60, minutes % 60);
}

static void listItems(int list, const char *empty) {
  const PanelListData &L = g_lists[list - 1];
  for (int i = 0; i < L.total && i < ListMax; i++)
    add(K_LIST, I_ENTRY, L.names[i][0] ? L.names[i] : "?",
        i == L.active ? ">" : (list == 3 && i == L.def ? "*" : ""), list, i);
  if (L.total == 0) add(K_TEXT, I_NONE, empty);
}

static void sleepText(char *v, size_t n) {
  int left = alarmClock.sleepLeft();
  if (left) snprintf(v, n, "%d min", left);
  else snprintf(v, n, "off");
}

static void alarmStationText(const AlarmSet &a, char *v, size_t n) {
  if (a.station == AlarmBeep) snprintf(v, n, "Beep");
  else if (a.station == AlarmMusic) snprintf(v, n, "Music");
  else if (a.station >= 0 && a.station < radio.favCount) snprintf(v, n, "%s", radio.favs[a.station].name);
  else snprintf(v, n, "Last station");
}

/** Fills g_items for a screen from the state as it is now (values stay live while the menu is open). */
static void build(uint8_t s) {
  g_itemCount = 0;
  char v[24];
  switch (s) {
    case S_TOP:
      g_title = "Menu";
      break;

    // ---- the board's radio ----
    case S_RADIOM:
      g_title = "Radio";
      if (radio.url[0] && !radio.music) {
        bool on = radio.source == SRC_RADIO && radio.playing;
        add(K_ACTION, I_RPLAY, on ? "Stop" : "Play", on ? "" : radio.station);
      }
      add(K_SUB, I_NONE, "Stations", "", S_RFAVS);
      add(K_SUB, I_NONE, "Recent", "", S_RRECENT);
      add(K_SUB, I_NONE, "Search", "", S_RSEARCH);
      add(K_ACTION, I_RTOP, "Top Germany");
      add(K_SUB, I_NONE, "Genres", "", S_RGENRES);
      add(K_SUB, I_NONE, "Songs", "", S_SONGS);
      if (radio.url[0] && !radio.music) {
        if (radio.favIndex >= 0) add(K_ACTION, I_RREMOVE, "Remove station");
        else add(K_ACTION, I_RSAVE, "Save station");
      }
      sleepText(v, sizeof v);
      add(K_TOGGLE, I_SLEEP, "Sleep timer", v);
      break;
    case S_RFAVS:
      g_title = "Stations";
      for (int i = 0; i < radio.favCount; i++)
        add(K_STATION, I_ENTRY, radio.favs[i].name, i == radio.favIndex && radio.playing ? ">" : "", 0, i);
      if (!radio.favCount) add(K_TEXT, I_NONE, "None yet: Top or Genres");
      break;
    case S_RRECENT:
      g_title = "Recent";
      for (int i = 0; i < radio.recentCount; i++)
        add(K_STATION, I_ENTRY, radio.recent[i].name,
            !strcmp(radio.recent[i].url, radio.url) && radio.playing ? ">" : "", 2, i);
      if (!radio.recentCount) add(K_TEXT, I_NONE, "Nothing played yet");
      break;
    case S_SONGS: {
      // What was played lately (radio titles and AirPlay songs), the newest first; the selected one scrolls.
      g_title = "Songs";
      SongEntry e;
      char l[NameLen];
      for (int i = 0; songs.get(i, e) && g_itemCount < MaxItems; i++) {
        snprintf(l, sizeof l, "%s%s%s", e.time, e.time[0] ? " " : "", e.title);
        add(K_TEXT, I_NONE, l);
      }
      if (!g_itemCount) add(K_TEXT, I_NONE, "No songs yet");
      break;
    }
    case S_RGENRES:
      g_title = "Genres";
      for (int i = 0; i < GenreCount; i++) add(K_ACTION, I_RGENRE, Genres[i][0], "", 0, i);
      break;
    case S_RFOUND:
      g_title = radio.foundTitle;
      if (radio.browsing) { add(K_TEXT, I_NONE, "Loading ..."); break; }
      for (int i = 0; i < radio.foundCount; i++)
        add(K_STATION, I_ENTRY, radio.found[i].name,
            !strcmp(radio.found[i].url, radio.url) && radio.playing ? ">" : radio.isFavorite(radio.found[i].url) ? "*" : "", 1, i);
      if (!radio.foundCount) add(K_TEXT, I_NONE, WiFi.status() == WL_CONNECTED ? "Nothing found" : "No Wi-Fi");
      break;
    case S_RSEARCH:
      g_title = "Search";
      break;

    // ---- the music library ----
    case S_MUSIC: {
      if (!music.ready() && !music.inPods()) {
        g_title = "Music";
        if (music.searching) { add(K_TEXT, I_NONE, "Searching ..."); break; }
        for (int i = 0; i < music.foundCount; i++) add(K_ACTION, I_MSERVER, music.found[i].name, "", 0, i);
        if (!music.foundCount) add(K_TEXT, I_NONE, music.error[0] ? music.error : "No server yet");
        add(K_ACTION, I_MSEARCH, "Search servers");
        if (music.feedCount) add(K_ACTION, I_MPODS, "Podcasts");
        if (tidal.linked()) add(K_ACTION, I_MTIDAL, "Tidal");
        break;
      }
      g_title = music.listTitle;
      if (music.loading) { add(K_TEXT, I_NONE, "Loading ..."); break; }
      // A new page: the cursor to its top (or back where it was, after going up).
      static uint32_t seenGen = 0;
      if (seenGen != music.listGen) {
        seenGen = music.listGen;
        menu.sel = music.restoreSel >= 0 ? music.restoreSel : 0;
        menu.top = max(0, menu.sel - Rows + 1);
        music.restoreSel = -1;
      }
      bool tracks = false;
      for (int i = 0; i < music.count; i++) if (!music.list[i].folder) tracks = true;
      if (music.start > 0) add(K_ACTION, I_MLESS, "Previous page");
      if (tracks) {
        add(K_ACTION, I_MALL, "Play all");
        add(K_ACTION, I_MSHUF, "Shuffle all");
      }
      for (int i = 0; i < music.count; i++) {
        const MEntry &e = music.list[i];
        if (e.folder && e.artist[0] && music.mixed()) {
          char both[NameLen];
          snprintf(both, sizeof both, "%.30s - %s", e.artist, e.title);
          add(K_MUSIC, I_ENTRY, both, "", 1, i);
        } else if (e.folder) add(K_MUSIC, I_ENTRY, e.title, "", 1, i);
        else {
          bool on = radio.music && radio.playing && !strcmp(e.url, radio.url);
          if (on) snprintf(v, sizeof v, ">");
          else if (e.durS) snprintf(v, sizeof v, "%lu:%02lu", (unsigned long)(e.durS / 60), (unsigned long)(e.durS % 60));
          else v[0] = 0;
          add(K_MUSIC, I_ENTRY, e.title, v, 0, i);
        }
      }
      if (music.start + music.count < music.total) {
        snprintf(v, sizeof v, "%d more", music.total - music.start - music.count);
        add(K_ACTION, I_MMORE, "Next page", v);
      }
      if (!music.count) add(K_TEXT, I_NONE, music.error[0] ? music.error : Music::isSearch(music.listId) ? "Nothing found" : "Empty");
      if (music.depth == 0 && !music.inPods()) {
        add(K_ACTION, I_MFIND, tidal.linked() ? "Search server" : "Search");
        if (music.feedCount) add(K_ACTION, I_MPODS, "Podcasts");
        if (tidal.linked()) add(K_ACTION, I_MTIDAL, "Tidal");
        add(K_TOGGLE, I_MSHUFFLE, "Shuffle", onOff(music.shuffle));
        add(K_ACTION, I_MSEARCH, "Server", music.serverName);
      }
      if (!strcmp(music.listId, "#tdl")) {
        add(K_ACTION, I_MFIND, "Search Tidal");
        add(K_TOGGLE, I_MSHUFFLE, "Shuffle", onOff(music.shuffle));
      }
      break;
    }

    case S_MWHAT:
      g_title = "Search for";
      add(K_ACTION, I_MKIND, "Artists", "", 0, 'r');
      add(K_ACTION, I_MKIND, "Albums", "", 0, 'a');
      add(K_ACTION, I_MKIND, "Tracks", "", 0, 't');
      break;

    // ---- verpixeld ----
    case S_VPX:
      g_title = "verpixeld";
      if (radio.source != SRC_VERPIXELD) add(K_ACTION, I_TOVPX, "Listen to verpixeld");
      add(K_SUB, I_NONE, "Favorites", "", S_FAVS);
      add(K_SUB, I_NONE, "Radio", "", S_RADIO);
      add(K_SUB, I_NONE, "Wall", onOff(host.setFlags & 4), S_WALL);
      if (host.sleepMin) snprintf(v, sizeof v, "%u min", host.sleepMin);
      else snprintf(v, sizeof v, "off");
      add(K_TOGGLE, I_VSLEEP, "Sleep timer", v);
      if (host.setFlags & 64) hhmm(v, sizeof v, host.alarmMin);
      else snprintf(v, sizeof v, "off");
      add(K_SUB, I_NONE, "Alarm", v, S_VALARM);
      add(K_SUB, I_NONE, "Playback", "", S_PLAYBACK);
      break;
    case S_FAVS:
      g_title = "Favorites";
      listItems(1, "No favorites yet");
      break;
    case S_RADIO:
      g_title = "verpixeld radio";
      listItems(2, "No stations yet");
      break;
    case S_WALL:
      g_title = "Wall";
      add(K_SUB, I_NONE, "Layouts", "", S_LAYOUTS);
      add(K_TOGGLE, I_WALLON, "Wall", onOff(host.setFlags & 4));
      add(K_TOGGLE, I_VIS, "Visualizer", onOff(host.setFlags & 32));
      snprintf(v, sizeof v, "%d %%", menu.pendingWall >= 0 ? menu.pendingWall : host.wallBright);
      add(K_VALUE, I_WALLBRIGHT, "Brightness", v);
      break;
    case S_LAYOUTS:
      g_title = "Layouts";
      listItems(3, "No layouts");
      break;
    case S_VALARM:
      g_title = "verpixeld alarm";
      add(K_TOGGLE, I_ALARMON, "Alarm", onOff(host.setFlags & 64));
      hhmm(v, sizeof v, menu.pendingAlarm >= 0 ? menu.pendingAlarm : host.alarmMin);
      add(K_VALUE, I_ALARMTIME, "Time", v);
      break;
    case S_PLAYBACK:
      g_title = "Playback";
      add(K_TOGGLE, I_SHUFFLE, "Shuffle", onOff(host.setFlags & 1));
      add(K_TOGGLE, I_REPEAT, "Repeat", onOff(host.setFlags & 2));
      add(K_ACTION, I_REMEMBER, "Remember song");
      break;

    // ---- the board's alarms ----
    case S_ALARMS:
      g_title = "Alarm";
      for (int i = 0; i < AlarmCount; i++) {
        char l[16];
        snprintf(l, sizeof l, "Alarm %d", i + 1);
        alarmClock.describe(i, v, sizeof v);
        add(K_SUB, I_NONE, l, v, S_ALARMX, i);
      }
      sleepText(v, sizeof v);
      add(K_TOGGLE, I_SLEEP, "Sleep timer", v);
      if (!haveTime()) add(K_TEXT, I_NONE, "No time yet (Wi-Fi)");
      break;
    case S_ALARMX: {
      static char title[12];
      snprintf(title, sizeof title, "Alarm %d", menu.alarmIdx + 1);
      g_title = title;
      const AlarmSet &a = alarmClock.set[menu.alarmIdx];
      add(K_TOGGLE, I_A_ON, "Alarm", onOff(a.on));
      hhmm(v, sizeof v, menu.pendingAlarm >= 0 ? menu.pendingAlarm : a.minute);
      add(K_VALUE, I_A_TIME, "Time", v);
      add(K_VALUE, I_A_DAYS, "Days", DayNames[a.days % 4]);
      alarmStationText(a, v, sizeof v);
      add(K_VALUE, I_A_STATION, "Wake with", v);
      snprintf(v, sizeof v, "%u", a.volume);
      add(K_VALUE, I_A_VOL, "Volume", v);
      add(K_ACTION, I_A_TEST, "Try it now");
      break;
    }

    // ---- the board's settings ----
    case S_SOUND:
      g_title = "Sound";
      snprintf(v, sizeof v, "%+d dB", cfg.bass);
      add(K_VALUE, I_BASS, "Bass", v);
      snprintf(v, sizeof v, "%u Hz", cfg.bassHz);
      add(K_VALUE, I_BASSF, "Bass at", v);
      snprintf(v, sizeof v, "%+d dB", cfg.treble);
      add(K_VALUE, I_TREBLE, "Treble", v);
      if (cfg.balance == 0) snprintf(v, sizeof v, "center");
      else snprintf(v, sizeof v, cfg.balance < 0 ? "L %d" : "R %d", abs(cfg.balance));
      add(K_VALUE, I_BALANCE, "Balance", v);
      add(K_TOGGLE, I_STEREO, "Stereo", onOff(cfg.stereo));
      add(K_TOGGLE, I_SPEAKER, "Speaker", onOff(cfg.speaker));
      add(K_ACTION, I_TONEL, "Test tone left");
      add(K_ACTION, I_TONER, "Test tone right");
      break;
    case S_DISPLAY:
      g_title = "Display";
      snprintf(v, sizeof v, "%d %%", (int)(100 - cfg.vfdBright * 94 / 15));
      add(K_VALUE, I_VFDB, "Brightness", v);
      // The view stays as chosen; the animation (a Pioneer scene) takes over after some quiet minutes.
      add(K_VALUE, I_VIEW, "View", ViewNames[cfg.view % FirstScene]);
      add(K_VALUE, I_ANIM, "Anim.", cfg.anim ? ViewNames[FirstScene + (cfg.anim - 1) % SceneCount] : "off");
      if (cfg.anim) {
        snprintf(v, sizeof v, "%u min", cfg.animAfter);
        add(K_VALUE, I_ANIMAFTER, "Anim. after", v);
        if (cfg.sceneMin) snprintf(v, sizeof v, "%u min", cfg.sceneMin);
        else snprintf(v, sizeof v, "off");
        add(K_VALUE, I_SCENEMIN, "Anim. change", v);
      }
      add(K_TOGGLE, I_FESTIVE, "Holiday anim.", onOff(cfg.festive));   // by itself on 24 and 31 December
      add(K_VALUE, I_IDLE, "Idle", cfg.idleMode == 2 ? "Scenes" : cfg.idleMode == 1 ? "Stars" : "Clock");
      add(K_TOGGLE, I_NIGHT, "Darker at night", onOff(cfg.nightDim));
      if (radio.available) add(K_TOGGLE, I_LOGOS, "Station logos", onOff(cfg.logos));
      break;
    case S_SETUP: {
      g_title = "Setup";
      add(K_ACTION, I_STANDBY, "Standby");
      if (power.valid) {   // the battery parts are fitted
        char b[24];
        add(K_ACTION, I_OFF, "Power off");
        snprintf(b, sizeof b, "%d%% %.2f V", (int)power.pct, (float)power.volts);
        add(K_TEXT, I_NONE, "Battery", b);
        add(K_TEXT, I_NONE, "Charger", power.plugged ? "plugged in" : "no");
      }
      add(K_SUB, I_NONE, "Wi-Fi network", "", S_WIFI);
      if (WiFi.status() == WL_CONNECTED) add(K_ACTION, I_SIGNIN, wlan.relay ? "Close Wi-Fi sign-in" : "Wi-Fi sign-in page");
      // Info as label and value, each short enough for a row next to the scroll bar (~19 signs).
      char t[24];
      add(K_TEXT, I_NONE, "IP", WiFi.localIP().toString().c_str());
      snprintf(t, sizeof t, "%d dBm ch%d", WiFi.RSSI(), WiFi.channel());
      add(K_TEXT, I_NONE, "Wi-Fi", t);
      float lostPct = audio.packets ? 100.0f * audio.lost() / (audio.packets + audio.lost()) : 0;
      snprintf(t, sizeof t, "%.2f %%", lostPct);
      add(K_TEXT, I_NONE, "Lost", t);
      snprintf(t, sizeof t, "%u ms", audio.targetMs);
      add(K_TEXT, I_NONE, "Buffer", t);
      add(K_TEXT, I_NONE, "verpixeld", millis() - host.lastSeen < 5000 ? "seen" : "not seen");
      if (airplay.available) {
        add(K_TEXT, I_NONE, "AirPlay", airplay.active ? airplay.client : airplay.parked ? "paused" : "ready");
        if (airplay.packets) {
          snprintf(t, sizeof t, "%lu / %lu", (unsigned long)airplay.lost, (unsigned long)airplay.resent);
          add(K_TEXT, I_NONE, "Lost / again", t);
        }
      }
      if (radio.source == SRC_RADIO) {
        snprintf(t, sizeof t, "%s %lu kbit/s", radio.codec, (unsigned long)radio.bitrate);
        add(K_TEXT, I_NONE, "Radio", t);
        if (radio.error[0]) add(K_TEXT, I_NONE, radio.error);
      }
      add(K_TEXT, I_NONE, g_hostname);
      add(K_TEXT, I_NONE, "Firmware", FW_VERSION);
      add(K_TEXT, I_NONE, "Update", g_fwState);
      add(K_TEXT, I_NONE, BOARD_NAME);
      snprintf(t, sizeof t, "%u KB", (unsigned)(ESP.getPsramSize() / 1024));
      add(K_TEXT, I_NONE, "PSRAM", t);
      add(K_TEXT, I_NONE, "Last start", resetReason());
      snprintf(t, sizeof t, "%u / %u KB", (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMinFreeHeap() / 1024));
      add(K_TEXT, I_NONE, "Free / min", t);
      add(K_ACTION, I_RESTART, "Restart");
      break;
    }
    case S_WIFI:   // the known networks (a click changes over), and a new one with a phone
      g_title = "Wi-Fi network";
      for (int i = 0; i < wlan.count; i++)
        add(K_ACTION, I_NET, wlan.nets[i].ssid, WiFi.status() == WL_CONNECTED && cfg.ssid == wlan.nets[i].ssid ? "on" : "", 0, i);
      add(K_ACTION, I_NETSETUP, "New, by phone");
      break;
  }
}

static void wake() { if (g_vfdTask) xTaskNotifyGive(g_vfdTask); }

static int topIndexOf(uint8_t screen) {
  for (int i = 0; i < topCount(); i++) if (topEntry(i)->screen == screen) return i;
  return 0;
}

static void openMenu() {
  menu.screen = S_TOP;
  // The carousel starts on what plays now.
  menu.sel = topIndexOf(radio.source == SRC_RADIO ? S_RADIOM : S_VPX);
  menu.carPos = menu.sel;
  menu.top = menu.depth = 0;
  menu.editing = false;
  menu.lastInput = menu.selSince = millis();
  menu.open = true;
  wake();
}

static void closeMenu() {
  menu.open = false;
  menu.editing = false;
  menu.pendingAlarm = menu.pendingWall = -1;
  wake();
}

/** Opening a list puts the cursor on the entry that plays. */
static void enter(uint8_t screen, int index = -1) {
  if (menu.depth < 6) {
    menu.stack[menu.depth] = menu.screen;
    menu.stackSel[menu.depth] = menu.sel;
    menu.depth++;
  }
  if (screen == S_RSEARCH) menu.wheelMusic = menu.screen == S_MUSIC;
  menu.screen = screen;
  menu.sel = menu.top = 0;
  menu.selSince = millis();
  if (screen == S_ALARMX) menu.alarmIdx = constrain(index, 0, AlarmCount - 1);
  int list = screen == S_FAVS ? 1 : screen == S_RADIO ? 2 : screen == S_LAYOUTS ? 3 : 0;
  if (list && g_lists[list - 1].active < g_lists[list - 1].total) menu.sel = g_lists[list - 1].active;
  if (screen == S_RFAVS && radio.favIndex >= 0) menu.sel = radio.favIndex;
  if (screen == S_MUSIC) {
    if (!music.ready()) { if (!music.foundCount) music.search(); }
    else if (!music.count && !music.loading) music.home();
  }
}

static void back() {
  if (menu.depth == 0) { closeMenu(); return; }
  menu.depth--;
  menu.screen = menu.stack[menu.depth];
  menu.sel = menu.stackSel[menu.depth];
  menu.top = max(0, menu.sel - Rows + 1);
  menu.selSince = millis();
}

static void adjust(uint8_t id, int d) {
  uint32_t now = millis();
  bool fast = now - menu.lastTurn < 80;
  menu.lastTurn = now;
  AlarmSet &a = alarmClock.set[menu.alarmIdx];
  switch (id) {
    case I_BASS: cfg.bass = constrain(cfg.bass + d, -6, 6); audio.eqDirty = true; saveSoon(); break;
    case I_BASSF: {
      int k = 0;
      for (int i = 0; i < BassFreqCount; i++) if (BassFreqs[i] == cfg.bassHz) k = i;
      cfg.bassHz = BassFreqs[constrain(k + d, 0, BassFreqCount - 1)];
      audio.eqDirty = true; saveSoon(); break;
    }
    case I_TREBLE: cfg.treble = constrain(cfg.treble + d, -6, 6); audio.eqDirty = true; saveSoon(); break;
    case I_BALANCE: cfg.balance = constrain(cfg.balance + d, -10, 10); audio.eqDirty = true; saveSoon(); break;
    case I_VFDB: cfg.vfdBright = constrain((int)cfg.vfdBright - d, 0, 15); saveSoon(); break;
    case I_VIEW: cfg.view = (uint8_t)((cfg.view % FirstScene + FirstScene + (d > 0 ? 1 : -1)) % FirstScene); saveSoon(); break;
    case I_ANIM: cfg.anim = (uint8_t)((cfg.anim + SceneCount + 1 + (d > 0 ? 1 : -1)) % (SceneCount + 1)); saveSoon(); break;
    case I_ANIMAFTER: {
      static const uint8_t Steps[] = {1, 2, 5, 10, 15, 30};
      int i = 0;
      while (i < 6 && Steps[i] != cfg.animAfter) i++;
      cfg.animAfter = Steps[i >= 6 ? 1 : ((i + (d > 0 ? 1 : -1)) % 6 + 6) % 6];
      saveSoon();
      break;
    }
    case I_IDLE: cfg.idleMode = (cfg.idleMode + (d > 0 ? 1 : 2)) % 3; saveSoon(); break;
    case I_SCENEMIN: {
      static const uint8_t Steps[] = {0, 1, 5, 15, 30};
      int i = 0;
      while (i < 5 && Steps[i] != cfg.sceneMin) i++;
      cfg.sceneMin = Steps[((i + (d > 0 ? 1 : -1)) % 5 + 5) % 5];
      saveSoon();
      break;
    }
    case I_WALLBRIGHT:
      if (menu.pendingWall < 0) menu.pendingWall = host.wallBright;
      menu.pendingWall = constrain(menu.pendingWall + d * 5, 0, 100);
      net.sendKey(10, (uint16_t)menu.pendingWall);   // the wall follows while turning
      break;
    case I_ALARMTIME:
      if (menu.pendingAlarm < 0) menu.pendingAlarm = host.alarmMin < 1440 ? host.alarmMin : 7 * 60;
      menu.pendingAlarm = ((menu.pendingAlarm + d * 5) % 1440 + 1440) % 1440;
      break;
    case I_A_TIME:
      // One minute a detent, five when turned quickly.
      if (menu.pendingAlarm < 0) menu.pendingAlarm = a.minute;
      menu.pendingAlarm = ((menu.pendingAlarm + d * (fast ? 5 : 1)) % 1440 + 1440) % 1440;
      break;
    case I_A_DAYS: a.days = (uint8_t)(((a.days + d) % 4 + 4) % 4); break;
    case I_A_STATION: {
      // Music, beep, last station, then the favorites.
      int n = radio.favCount + 3, i = a.station + 3;
      a.station = (int8_t)(((i + d) % n + n) % n - 3);
      break;
    }
    case I_A_VOL: a.volume = (uint8_t)constrain(a.volume + d * 5, 5, 100); break;
  }
}

/** Leaves a value: times go out only now (not on every step), alarm settings are saved. */
static void commit(uint8_t id) {
  if (id == I_ALARMTIME && menu.pendingAlarm >= 0) {
    net.sendKey(15, (uint16_t)menu.pendingAlarm);
    char t[32];
    hhmm(t, sizeof t, menu.pendingAlarm);
    char msg[40];
    snprintf(msg, sizeof msg, "Alarm %s", t);
    toast(msg);
  }
  if (id == I_A_TIME && menu.pendingAlarm >= 0) {
    AlarmSet &a = alarmClock.set[menu.alarmIdx];
    a.minute = (uint16_t)menu.pendingAlarm;
    a.on = true;   // setting a time means: wake me then
  }
  if (id == I_A_TIME || id == I_A_DAYS || id == I_A_STATION || id == I_A_VOL) alarmClock.save();
  if (id == I_WALLBRIGHT && menu.pendingWall >= 0) {
    // VSET follows within a second; keep showing the chosen value until then.
    host.wallBright = (uint8_t)menu.pendingWall;
  }
  menu.pendingAlarm = menu.pendingWall = -1;
}

static void activate(const MItem &it) {
  char msg[48];
  switch (it.kind) {
    case K_SUB: enter(it.target, it.index); break;
    case K_VALUE: menu.editing = true; menu.lastTurn = 0; break;
    case K_STATION: {
      const Station &s = it.target == 0 ? radio.favs[it.index] : it.target == 1 ? radio.found[it.index] : radio.recent[it.index];
      char name[StNameLen], url[StUrlLen];
      snprintf(name, sizeof name, "%s", s.name);    // the recent list changes when it starts
      snprintf(url, sizeof url, "%s", s.url);
      radio.play(name, url);
      radio.saveSource();
      toast(name);
      closeMenu();
      break;
    }
    case K_MUSIC:
      if (it.target == 1) { music.open(it.index, menu.sel); menu.sel = menu.top = 0; }
      else {
        if (airplay.active) { toast("AirPlay is playing"); break; }
        music.play(it.index);
        toast(it.label);
        closeMenu();
      }
      break;
    case K_LIST: {
      if (radio.source != SRC_VERPIXELD) { radio.toVerpixeld(); radio.saveSource(); }   // verpixeld plays again
      const PanelListData &L = g_lists[it.target - 1];
      net.sendKey(12, (uint16_t)((it.target << 12) | it.index), L.gen);
      snprintf(msg, sizeof msg, "%s", it.label);
      toast(msg);
      closeMenu();
      break;
    }
    case K_TOGGLE:
      switch (it.id) {
        case I_WALLON: net.sendKey(11); break;
        case I_VIS: net.sendKey(13); break;
        case I_VSLEEP: net.sendKey(8); break;       // verpixeld steps: off, 15, 30, 60, 90 minutes
        case I_SLEEP: alarmClock.stepSleep(); break;
        case I_ALARMON: net.sendKey(14); break;
        case I_SHUFFLE: net.sendKey(6); break;
        case I_REPEAT: net.sendKey(7); break;
        case I_A_ON: {
          AlarmSet &a = alarmClock.set[menu.alarmIdx];
          a.on = !a.on;
          alarmClock.save();
          break;
        }
        case I_FESTIVE: cfg.festive = !cfg.festive; saveSoon(); break;
        case I_NIGHT: cfg.nightDim = !cfg.nightDim; saveSoon(); break;
        case I_LOGOS: cfg.logos = !cfg.logos; saveSoon(); break;
        case I_MSHUFFLE: music.setShuffle(!music.shuffle); break;
        case I_STEREO:
          cfg.stereo = !cfg.stereo;
          saveSettings();
          toast(cfg.stereo ? "Stereo" : "Mono");
          break;
        case I_SPEAKER:
          cfg.speaker = !cfg.speaker;
          saveSoon();
          toast(cfg.speaker ? "Speaker on" : "Line out only");
          break;
      }
      break;
    case K_ACTION:
      switch (it.id) {
        case I_REMEMBER: net.sendKey(16); toast("Song remembered"); break;
        case I_TONEL: audio.tone(1); toast("Tone left"); break;
        case I_TONER: audio.tone(2); toast("Tone right"); break;
        case I_RPLAY:
          if (radio.source == SRC_RADIO && radio.playing) { radio.stop(); toast("Stop"); }
          else { radio.play(radio.station, radio.url); radio.saveSource(); toast(radio.station); closeMenu(); }
          break;
        case I_TOVPX: radio.toVerpixeld(); radio.saveSource(); toast("verpixeld"); closeMenu(); break;
        case I_RSAVE:
          if (radio.addFav(radio.station, radio.url)) toast("Station saved");
          else toast(radio.favCount >= FavMax ? "List is full" : "Already saved");
          break;
        case I_RREMOVE: radio.removeFav(radio.favIndex); toast("Station removed"); break;
        case I_RTOP: radio.browse("top", "Top Germany"); enter(S_RFOUND); break;
        case I_MALL: music.playAll(false); toast("Play all"); closeMenu(); break;
        case I_MSHUF: music.playAll(true); toast("Shuffle"); closeMenu(); break;
        case I_MMORE: music.page(1); break;
        case I_MLESS: music.page(-1); break;
        case I_MSEARCH: music.forget(); music.search(); break;
        case I_MSERVER: music.chooseServer(it.index); break;
        case I_MFIND: enter(S_RSEARCH); break;
        case I_MKIND: {
          // Back to the music, where the hits come as a folder (hold goes back to where it was).
          char words[sizeof menu.query];
          snprintf(words, sizeof words, "%s", menu.query);
          for (char *p = words; *p; p++) *p = tolower(*p);
          back();
          music.find(words, Music::W_HERE, (char)it.index);
          menu.sel = menu.top = 0;
          break;
        }
        case I_MPODS: music.openPods(menu.sel); menu.sel = menu.top = 0; break;
        case I_MTIDAL: music.openTidal(menu.sel); menu.sel = menu.top = 0; break;
        case I_RGENRE: {
          char q[40];
          snprintf(q, sizeof q, "tag:%s", Genres[it.index][1]);
          radio.browse(q, Genres[it.index][0]);
          enter(S_RFOUND);
          break;
        }
        case I_A_TEST: closeMenu(); alarmClock.ring(menu.alarmIdx); break;
        case I_STANDBY: closeMenu(); alarmClock.enterStandby(); break;
        case I_OFF: closeMenu(); power.offWanted = true; break;   // the HW-775's button switches on again
        case I_SIGNIN: if (wlan.relay) wlan.stopRelay(); else if (!wlan.startRelay(true)) toast("Did not work"); closeMenu(); break;
        case I_NET:
          if (it.index < 0 || it.index >= wlan.count) break;
          {
            bool here = WiFi.status() == WL_CONNECTED && cfg.ssid == wlan.nets[it.index].ssid;
            wlan.toFront(it.index);        // the first one that is there is taken at the start
            if (here) closeMenu();
            else restartNow();
          }
          break;
        case I_NETSETUP: g_setupOnce = SetupMagic; restartNow(); break;
        case I_RESTART: toast("Restart"); restartNow(); break;
      }
      break;
  }
}

// ---- the letter wheel ----

static void searchNow() {
  if (strlen(menu.query) < 2) return;
  char q[40], t[32];
  snprintf(q, sizeof q, "name:%s", menu.query);
  snprintf(t, sizeof t, "\"%s\"", menu.query);
  radio.browse(q, t);
  menu.queryAt = 0;
}

static bool foundIsQuery() {
  char q[40];
  snprintf(q, sizeof q, "name:%s", menu.query);
  return !strcmp(radio.foundQuery, q);
}

static void wheelEvent(Ev e, int d) {
  switch (e) {
    case Ev::Turn:
      menu.wheel = ((menu.wheel + d) % WheelCount + WheelCount) % WheelCount;
      break;
    case Ev::PressTurn:
      menu.wheel = ((menu.wheel + d * 5) % WheelCount + WheelCount) % WheelCount;
      break;
    case Ev::Click:
    case Ev::Double: {
      char c = WheelChars[menu.wheel];
      size_t n = strlen(menu.query);
      if (c == WH_OK) {
        if (n < 2) { toast("Two letters at least"); break; }
        if (menu.wheelMusic) {
          back();
          enter(S_MWHAT);
          break;
        }
        if (!foundIsQuery() && !radio.browsing) searchNow();
        enter(S_RFOUND);
      } else if (c == WH_DEL) {
        if (n) menu.query[n - 1] = 0;
        menu.queryAt = millis();
      } else if (n < sizeof menu.query - 1) {
        menu.query[n] = c;
        menu.query[n + 1] = 0;
        menu.queryAt = millis();
      }
      break;
    }
    case Ev::Hold:
    case Ev::LongHold:
      back();
      break;
  }
}

static void menuEvent(Ev e, int d) {
  if (menu.screen == S_RSEARCH) { wheelEvent(e, d); return; }
  if (menu.screen == S_TOP) {
    int n = topCount();
    switch (e) {
      case Ev::Turn: case Ev::PressTurn: menu.sel = ((menu.sel + d) % n + n) % n; menu.selSince = millis(); break;
      case Ev::Click: case Ev::Double: enter(topEntry(menu.sel)->screen); break;
      case Ev::Hold: case Ev::LongHold: closeMenu(); break;
    }
    return;
  }
  build(menu.screen);
  if (g_itemCount == 0) { back(); return; }
  menu.sel = constrain(menu.sel, 0, g_itemCount - 1);
  MItem it = g_items[menu.sel];
  int before = menu.sel;
  switch (e) {
    case Ev::Turn:
      if (menu.editing) adjust(it.id, d);
      else menu.sel = ((menu.sel + d) % g_itemCount + g_itemCount) % g_itemCount;
      break;
    case Ev::PressTurn:
      if (!menu.editing) menu.sel = constrain(menu.sel + d * Rows, 0, g_itemCount - 1);
      break;
    case Ev::Click:
    case Ev::Double:
      if (menu.editing) { commit(it.id); menu.editing = false; }
      else activate(it);
      break;
    case Ev::Hold:
    case Ev::LongHold:
      if (menu.editing) { menu.editing = false; menu.pendingAlarm = menu.pendingWall = -1; alarmClock.load(); }
      else if (menu.screen == S_MUSIC && music.up()) {}   // one folder up (the cursor comes back with it)
      else back();
      break;
  }
  if (menu.sel != before) menu.selSince = millis();
}

/** Everything the encoder does, from the input task (and /ui on the web server). */
static void uiEvent(Ev e, int d) {
  if (smoke.onEvent(e)) {   // before everything else, the alarm clock too
    if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
    return;
  }
  if (!menu.lock) menu.lock = xSemaphoreCreateMutex();
  xSemaphoreTake(menu.lock, portMAX_DELAY);
  uint32_t now = millis();
  // Any use of the knob ends an animation; a click (or double click) does only that: it does not also
  // pause or skip. Turning still sets the volume, holding still opens the menu.
  bool leftAnim = g_animShown && !menu.open && !g_standby && !alarmClock.ringing;
  g_lastKnob = now;
  if (leftAnim) {
    g_animShown = false;
    if (e == Ev::Click || e == Ev::Double) {
      xSemaphoreGive(menu.lock);
      if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
      return;
    }
  }
  if (alarmClock.ringing) {
    alarmClock.onEvent(e, d);
  } else if (g_standby) {
    // Standby: a click switches on; turning or holding does nothing (no surprise in the dark).
    if (e == Ev::Click || e == Ev::Double) { alarmClock.wake(); toast("Hello"); }
  } else if (e == Ev::LongHold) {
    // Held 3 s (the menu opened at 0.6 s on the way): standby.
    closeMenu();
    alarmClock.enterStandby();
  } else if (menu.open) {
    menu.lastInput = now;
    menuEvent(e, d);
  } else {
    static uint32_t lastTurn = 0;
    bool isRadio = radio.source == SRC_RADIO, isAir = radio.source == SRC_AIRPLAY;
    bool pausedTrack = isRadio && radio.music && radio.playing && radio.paused;
    if (!pausedTrack) g_seekPreview = -1;
    switch (e) {
      case Ev::Turn:
        if (pausedTrack) {
          // Where it goes on: 10 s a detent, a minute when turned fast; a click plays from there.
          int step = now - lastTurn < 60 ? 60 : 10;
          lastTurn = now;
          int32_t p = (g_seekPreview >= 0 ? g_seekPreview : (int32_t)radio.position()) + d * step;
          int32_t top = radio.durS > 3 ? (int32_t)radio.durS - 3 : 0x7FFFFFFF;
          g_seekPreview = constrain(p, 0, top);
          char t[24];
          snprintf(t, sizeof t, "%s %ld:%02ld", d > 0 ? ">>" : "<<", (long)(g_seekPreview / 60), (long)(g_seekPreview % 60));
          toast(t);
          break;
        } else {
          int step = now - lastTurn < 60 ? 4 : 2;   // faster turns, bigger steps
          lastTurn = now;
          setOwnVolume((int)cfg.volume + d * step);
          if (isAir) airplay.remoteVolume(cfg.volume);   // the phone's slider follows
          break;
        }
      case Ev::Click:
        if (isAir) {
          if (!airplay.active && !airplay.parked) toast("AirPlay ended");
          else if (!airplay.canRemote()) toast("Phone has no remote");
          else {
            bool play = airplay.paused || !airplay.active;
            airplay.remote("playpause");
            toast(play ? "Play" : "Pause");
          }
        } else if (pausedTrack && g_seekPreview >= 0) {
          radio.seek((uint32_t)g_seekPreview);   // goes on from there
          g_seekPreview = -1;
          toast("Play");
        } else if (isRadio && radio.music) {
          if (radio.playing) { toast(radio.paused ? "Play" : "Pause"); radio.pause(); }
          else if (music.hasNow) { music.again(); toast("Play"); }
        } else if (isRadio) {
          if (radio.playing) { radio.stop(); toast("Stop"); }
          else if (radio.url[0]) { radio.play(radio.station, radio.url); toast(radio.station); }
          else if (radio.favCount) { radio.playFav(0); toast(radio.favs[0].name); }
        } else {
          if (!net.ctlPort || millis() - host.lastSeen > 5000) toast("verpixeld not found");
          else {
            net.sendKey(1);
            toast(host.state == Playing ? "Pause" : "Play");
            net.keyCheck(host.state);   // a word if verpixeld does nothing with it
          }
        }
        break;
      case Ev::Double: setOwnMute(!cfg.muted); break;
      case Ev::PressTurn:
        if (isAir) {
          airplay.remote(d > 0 ? "nextitem" : "previtem");
          toast(d > 0 ? "Next" : "Previous");
        } else if (isRadio && radio.music) {
          if (d > 0) music.next(); else music.prev();
          toast(d > 0 ? "Next" : "Previous");
        } else if (isRadio) {
          int n = radio.stepFav(d > 0 ? 1 : -1);
          if (n >= 0) toast(radio.favs[n].name);
        } else {
          net.sendKey(d > 0 ? 4 : 3);
          toast(d > 0 ? "Next" : "Previous");
        }
        break;
      case Ev::Hold: openMenu(); break;
      case Ev::LongHold: break;
    }
  }
  xSemaphoreGive(menu.lock);
  wake();
}

/** From loop(): closes the menu after 15 s without input (40 s in the search); searches a moment after
    the last letter. */
static void menuLoop() {
  if (!menu.open) return;
  if (!menu.lock) menu.lock = xSemaphoreCreateMutex();
  xSemaphoreTake(menu.lock, portMAX_DELAY);
  // The time after the lock, and signed: taken before it, a turn while waiting made lastInput newer than
  // "now", the unsigned difference huge, and the menu closed at once (04.12.).
  uint32_t now = millis();
  if (menu.screen == S_RSEARCH && !menu.wheelMusic && menu.queryAt && (int32_t)(now - menu.queryAt) > 1200 && !radio.browsing)
    searchNow();
  int32_t limit = menu.screen == S_RSEARCH || menu.screen == S_RFOUND || menu.screen == S_MUSIC ? 40000 : 15000;
  if ((int32_t)(now - menu.lastInput) > limit) {
    if (menu.editing) commit(g_items[menu.sel].id);
    closeMenu();
  }
  xSemaphoreGive(menu.lock);
}

// ---- drawing ----

/** A small right-pointing triangle: "plays now". */
static void playMark(U8G2 &g, int x, int y) { g.drawTriangle(x, y - 7, x, y - 1, x + 4, y - 4); }

/** Clears every other pixel in a box: a "dim" look for the carousel's neighbours (one bit per pixel). */
static void dither(U8G2 &g, int x0, int y0, int w, int h) {
  g.setDrawColor(0);
  for (int y = max(0, y0); y < min(64, y0 + h); y++)
    for (int x = max(0, x0 + ((y + x0) & 1)); x < min(128, x0 + w); x += 2) g.drawPixel(x, y);
  g.setDrawColor(1);
}

/** An arc of points (angles in degrees, 0 = right, counter-clockwise), radius r around cx, cy. */
static void arc(U8G2 &g, int cx, int cy, float r, float a0, float a1) {
  float step = 60.0f / max(4.0f, r * 6);
  for (float a = a0; a <= a1; a += step) {
    float rad = a * PI / 180;
    int x = (int)lroundf(cx + cosf(rad) * r), y = (int)lroundf(cy - sinf(rad) * r);
    if (x >= 0 && x < 128 && y >= 0 && y < 64) g.drawPixel(x, y);
  }
}

/** The carousel's symbols, about 32 x 32 around cx, cy; "live" ones move while they are in the middle. */
static void drawIcon(U8G2 &g, uint8_t icon, int cx, int cy, uint32_t now, bool live) {
  float t = now / 1000.0f;
  switch (icon) {
    case IC_RADIO: {
      // A lattice mast with a beacon; waves go out from the top one after the other.
      int top = cy - 9, foot = cy + 14;
      g.drawLine(cx, top, cx - 8, foot);
      g.drawLine(cx, top, cx + 8, foot);
      for (int k = 0; k < 4; k++) {
        int y0 = top + 3 + k * 5, y1 = min(foot, y0 + 5);
        int w0 = 8 * (y0 - top) / (foot - top), w1 = 8 * (y1 - top) / (foot - top);
        g.drawLine(cx - w0, y0, cx + w1, y1);
        g.drawLine(cx + w0, y0, cx - w1, y1);
      }
      g.drawVLine(cx, top - 5, 5);
      g.drawDisc(cx, top - 6, 1);
      int waves = live ? (int)(now / 600) % 4 : 3;
      for (int k = 0; k < waves; k++) {
        float r = 5 + k * 4;
        arc(g, cx, top - 6, r, -40, 40);
        arc(g, cx, top - 6, r, 140, 220);
      }
      break;
    }
    case IC_MUSIC: {
      // Two beamed eighth notes; they hop in turn to the beat while they are in the middle.
      int h1 = live ? (int)lroundf(2 * fmaxf(0, sinf(t * 6.0f))) : 0;
      int h2 = live ? (int)lroundf(2 * fmaxf(0, sinf(t * 6.0f + PI))) : 0;
      int x1 = cx - 9, y1 = cy + 9 - h1, x2 = cx + 7, y2 = cy + 6 - h2;
      g.drawFilledEllipse(x1, y1, 4, 3);
      g.drawFilledEllipse(x2, y2, 4, 3);
      g.drawBox(x1 + 3, y1 - 17, 2, 17);
      g.drawBox(x2 + 3, y2 - 17, 2, 17);
      for (int k = 0; k < 3; k++) g.drawLine(x1 + 3, y1 - 17 + k, x2 + 4, y2 - 17 + k);
      break;
    }
    case IC_VPX: {
      // A small pixel wall; a wave of light runs over it.
      for (int r = 0; r < 4; r++)
        for (int c = 0; c < 6; c++) {
          int x = cx - 15 + c * 5, y = cy - 10 + r * 5;
          bool on = live ? sinf(c * 0.9f + r * 0.6f - t * 3.0f) > 0 : ((c + r) % 3 != 0);
          if (on) g.drawBox(x, y, 4, 4);
          else g.drawFrame(x, y, 4, 4);
        }
      g.drawHLine(cx - 16, cy + 11, 31);
      g.drawLine(cx - 6, cy + 11, cx - 9, cy + 15);
      g.drawLine(cx + 6, cy + 11, cx + 9, cy + 15);
      break;
    }
    case IC_ALARM: {
      // An alarm clock with two bells; it shakes now and then, with the time on its face.
      int shake = live && (now % 2400) < 500 ? (((now / 60) % 2) ? 1 : -1) : 0;
      int x = cx + shake, y = cy + 2;
      g.drawDisc(x - 9, y - 11, 4);
      g.drawDisc(x + 9, y - 11, 4);
      g.setDrawColor(0);
      g.drawDisc(x, y, 12);
      g.setDrawColor(1);
      g.drawCircle(x, y, 11);
      g.drawCircle(x, y, 10);
      g.drawLine(x - 7, y + 9, x - 10, y + 13);
      g.drawLine(x + 7, y + 9, x + 10, y + 13);
      int s = secondsOfDay();
      if (s < 0) s = 10 * 3600 + 10 * 60;
      float hm = ((s / 3600) % 12 + (s / 60 % 60) / 60.0f) * 30 * PI / 180, mm = (s / 60 % 60) * 6 * PI / 180;
      g.drawLine(x, y, x + (int)lroundf(sinf(hm) * 5), y - (int)lroundf(cosf(hm) * 5));
      g.drawLine(x, y, x + (int)lroundf(sinf(mm) * 8), y - (int)lroundf(cosf(mm) * 8));
      if (shake) { arc(g, x, y - 4, 16, 115, 145); arc(g, x, y - 4, 16, 35, 65); }
      break;
    }
    case IC_SOUND: {
      // A loudspeaker; the waves follow the music (or breathe without).
      g.drawBox(cx - 13, cy - 5, 6, 10);
      g.drawTriangle(cx - 7, cy - 5, cx + 1, cy - 12, cx + 1, cy + 12);
      g.drawTriangle(cx - 7, cy - 5, cx - 7, cy + 5, cx + 1, cy + 12);
      float lv = audio.live ? constrain((dbOf(max(audio.rmsL, audio.rmsR)) + 40) / 34, 0.0f, 1.0f)
                            : 0.5f + 0.5f * sinf(t * 2);
      int waves = live ? 1 + (int)(lv * 2.99f) : 3;
      for (int k = 0; k < waves; k++) arc(g, cx + 1, cy, 6 + k * 5, -45, 45);
      break;
    }
    case IC_DISPLAY: {
      // A small screen with moving bars.
      g.drawRFrame(cx - 15, cy - 12, 30, 21, 2);
      g.drawVLine(cx, cy + 9, 4);
      g.drawHLine(cx - 6, cy + 13, 13);
      for (int i = 0; i < 6; i++) {
        float v = live ? (audio.live ? audio.bands[i * 2 + 1] : 0.5f + 0.45f * sinf(t * 3 + i * 1.3f)) : 0.3f + 0.1f * i;
        int h = 2 + (int)(constrain(v, 0.0f, 1.0f) * 14);
        g.drawBox(cx - 12 + i * 4, cy + 6 - h, 3, h);
      }
      break;
    }
    case IC_SETUP: {
      // A gear that turns slowly while it is chosen.
      float a0 = live ? t * 0.8f : 0;
      for (int k = 0; k < 8; k++) {
        float a = a0 + k * PI / 4, w = 0.2f;
        int x1 = cx + (int)lroundf(cosf(a - w) * 9), y1 = cy + (int)lroundf(sinf(a - w) * 9);
        int x2 = cx + (int)lroundf(cosf(a + w) * 9), y2 = cy + (int)lroundf(sinf(a + w) * 9);
        int x3 = cx + (int)lroundf(cosf(a + w * 0.7f) * 14), y3 = cy + (int)lroundf(sinf(a + w * 0.7f) * 14);
        int x4 = cx + (int)lroundf(cosf(a - w * 0.7f) * 14), y4 = cy + (int)lroundf(sinf(a - w * 0.7f) * 14);
        g.drawTriangle(x1, y1, x2, y2, x3, y3);
        g.drawTriangle(x1, y1, x3, y3, x4, y4);
      }
      g.drawDisc(cx, cy, 10);
      g.setDrawColor(0);
      g.drawDisc(cx, cy, 4);
      g.setDrawColor(1);
      break;
    }
  }
}

static void drawCarousel(U8G2 &g, uint32_t now) {
  int n = topCount();
  // Glide: the position follows the choice the short way round.
  float diff = menu.sel - menu.carPos;
  if (diff > n / 2.0f) diff -= n;
  if (diff < -n / 2.0f) diff += n;
  menu.carPos += fabsf(diff) < 0.02f ? diff : diff * 0.35f;
  menu.carPos = fmodf(menu.carPos + n, (float)n);

  for (int i = 0; i < n; i++) {
    float d = i - menu.carPos;
    if (d > n / 2.0f) d -= n;
    if (d < -n / 2.0f) d += n;
    if (fabsf(d) > 1.8f) continue;
    int cx = 64 + (int)lroundf(d * 48);
    bool mid = fabsf(d) < 0.5f;
    drawIcon(g, topEntry(i)->icon, cx, 25, now, mid && fabsf(diff) < 0.05f);
    if (!mid) dither(g, cx - 18, 6, 36, 38);
  }
  // Small arrows at the sides, the name below, dots for the position on top.
  g.drawTriangle(1, 25, 5, 21, 5, 29);
  g.drawTriangle(126, 25, 122, 21, 122, 29);
  const char *name = topEntry(menu.sel)->label;
  g.setFont(u8g2_font_helvB10_tr);
  g.drawStr((128 - g.getStrWidth(name)) / 2, 61, name);
  for (int i = 0; i < n; i++) {
    int x = 64 - (n - 1) * 3 + i * 6;
    if (i == menu.sel) g.drawBox(x - 1, 0, 3, 3);
    else g.drawPixel(x, 1);
  }
}

static void drawWheel(U8G2 &g, uint32_t now) {
  // Title bar with the hits on the right.
  g.setFont(u8g2_font_6x10_tf);
  g.drawBox(0, 0, 128, 11);
  g.setDrawColor(0);
  g.drawStr(2, 9, menu.wheelMusic ? "Search music" : "Search");
  char hits[16] = "";
  if (menu.wheelMusic) {}
  else if (radio.browsing) snprintf(hits, sizeof hits, "...");
  else if (foundIsQuery()) snprintf(hits, sizeof hits, "%d found", radio.foundCount);
  g.drawStr(126 - g.getStrWidth(hits), 9, hits);
  g.setDrawColor(1);

  // What is typed, with a blinking cursor; long ones show their end.
  g.setFont(u8g2_font_7x13B_tf);
  int w = g.getStrWidth(menu.query);
  int x = min(2, 118 - w);
  g.drawStr(x, 25, menu.query);
  if ((now / 400) % 2) g.drawBox(x + w + 1, 23, 6, 2);

  // The wheel: letters slide past a window in the middle.
  float diff = menu.wheel - menu.wheelPos;
  if (diff > WheelCount / 2.0f) diff -= WheelCount;
  if (diff < -WheelCount / 2.0f) diff += WheelCount;
  menu.wheelPos += fabsf(diff) < 0.02f ? diff : diff * 0.4f;
  menu.wheelPos = fmodf(menu.wheelPos + WheelCount, (float)WheelCount);
  g.drawHLine(0, 29, 128);
  g.drawHLine(0, 47, 128);
  for (int k = -6; k <= 6; k++) {
    int i = ((int)lroundf(menu.wheelPos) + k + WheelCount) % WheelCount;
    float d = i - menu.wheelPos;
    if (d > WheelCount / 2.0f) d -= WheelCount;
    if (d < -WheelCount / 2.0f) d += WheelCount;
    int cx = 64 + (int)lroundf(d * 13);
    if (cx < -8 || cx > 136) continue;
    char c = WheelChars[i];
    char s[4] = {c, 0};
    const char *label = c == WH_OK ? "OK" : c == WH_DEL ? "DEL" : c == ' ' ? "_" : s;
    bool big = strlen(label) == 1;
    bool sel = fabsf(d) < 0.5f;
    g.setFont(big ? u8g2_font_7x13B_tf : u8g2_font_5x8_tf);
    int lw = g.getStrWidth(label);
    int by = big ? 43 : 42;
    if (sel) {
      int bw = max(12, lw + 6);
      g.drawRBox(cx - bw / 2, 31, bw, 15, 2);
      g.setDrawColor(0);
      g.drawStr(cx - lw / 2, by, label);
      g.setDrawColor(1);
    } else {
      g.drawStr(cx - lw / 2, by, label);
    }
  }

  // Below: the first hit, or what to do.
  g.setFont(u8g2_font_5x8_tf);
  char line[64];
  if (menu.wheelMusic) snprintf(line, sizeof line, strlen(menu.query) < 2 ? "title, artist or album" : "OK = search");
  else if (radio.browsing) snprintf(line, sizeof line, "searching ...");
  else if (foundIsQuery() && radio.foundCount) snprintf(line, sizeof line, "%s%s", radio.found[0].name, radio.foundCount > 1 ? " ..." : "");
  else if (foundIsQuery()) snprintf(line, sizeof line, "nothing found");
  else if (strlen(menu.query) < 2) snprintf(line, sizeof line, "click = letter, hold = back");
  else snprintf(line, sizeof line, "OK = list of stations");
  g.drawUTF8(0, 60, line);
}

static void drawList(U8G2 &g, uint32_t now) {
  build(menu.screen);
  menu.sel = constrain(menu.sel, 0, max(0, g_itemCount - 1));
  if (menu.sel < menu.top) menu.top = menu.sel;
  if (menu.sel >= menu.top + Rows) menu.top = menu.sel - Rows + 1;

  // Title bar, inverted, with the position on the right.
  g.setFont(u8g2_font_6x10_tf);
  g.drawBox(0, 0, 128, 11);
  g.setDrawColor(0);
  char pos[12];
  snprintf(pos, sizeof pos, "%d/%d", menu.sel + 1, g_itemCount);
  int posX = 126 - g.getStrWidth(pos);
  g.drawStr(posX, 9, pos);
  // The title up to 4 px before the position; a long one (a folder's name) ends in "..".
  char title[72];
  snprintf(title, sizeof title, "%s", g_title);
  int room = posX - 4 - 2;
  if (g.getUTF8Width(title) > room) {
    int dots = g.getStrWidth("..");
    size_t n = strlen(title);
    while (n > 0) {
      do n--; while (n > 0 && (title[n] & 0xC0) == 0x80);   // whole UTF-8 characters
      title[n] = 0;
      if (g.getUTF8Width(title) + dots <= room) break;
    }
    strcat(title, "..");
  }
  g.drawUTF8(2, 9, title);
  g.setDrawColor(1);

  for (int r = 0; r < Rows; r++) {
    int i = menu.top + r;
    if (i >= g_itemCount) break;
    const MItem &it = g_items[i];
    int y = 12 + r * 13;
    bool sel = i == menu.sel;
    char value[28];
    snprintf(value, sizeof value, "%s", it.value);
    bool mark = (it.kind == K_LIST || it.kind == K_STATION || it.kind == K_MUSIC) && strcmp(it.value, ">") == 0;
    if (mark) value[0] = 0;
    // The row ends a few pixels left of the scroll bar, so its last sign (">") is never cut by it.
    int right = (g_itemCount > Rows ? 121 : 127);
    // A sub menu's ">" is drawn on its own at the right end, never clipped with a long value.
    bool arrow = it.kind == K_SUB || (it.kind == K_MUSIC && it.target == 1);   // a folder too
    int valueRight = right - (arrow || (sel && menu.editing) ? 8 : 0);   // room for ">" (also while editing)
    // The value in full when it fits next to the whole label; else (a station name) about half the row.
    int vw = 0;
    if (value[0]) {
      int full = g.getUTF8Width(value), lwAll = g.getUTF8Width(it.label);
      vw = min<int>(full, max<int>(60, valueRight - 13 - lwAll));
    }
    int labelRight = valueRight - (vw ? vw + (sel && menu.editing ? 13 : 6) : 0) - (mark ? 7 : 0);

    if (sel && !(menu.editing)) { g.drawBox(0, y, right + 1, 13); g.setDrawColor(0); }
    if (arrow) g.drawStr(right - 6, y + 10, ">");
    // The label; the selected one scrolls when it is too long.
    g.setClipWindow(0, y, labelRight, y + 13);
    int lw = g.getUTF8Width(it.label);
    if (sel && lw > labelRight - 4) {
      uint32_t t = now - menu.selSince;
      int span = lw + 24;
      int off = t < 1200 ? 0 : (int)(((t - 1200) * 30 / 1000) % span);
      g.drawUTF8(3 - off, y + 10, it.label);
      if (lw - off < labelRight) g.drawUTF8(3 - off + span, y + 10, it.label);
    } else {
      g.drawUTF8(3, y + 10, it.label);
    }
    g.setMaxClipWindow();
    if (mark) playMark(g, labelRight + 2, y + 11);
    if (vw) {
      int vx = valueRight - vw - 2;
      if (sel && menu.editing) {
        // The value being edited: inverted, with arrows.
        g.setDrawColor(1);
        g.drawBox(vx - 10, y, right + 1 - (vx - 10), 13);
        g.setDrawColor(0);
        g.drawStr(vx - 8, y + 10, "<");
        g.setClipWindow(vx, y, vx + vw, y + 13);
        g.drawUTF8(vx, y + 10, value);
        g.setMaxClipWindow();
        g.drawStr(right - 6, y + 10, ">");
        g.setDrawColor(1);
      } else {
        g.setClipWindow(vx, y, vx + vw + 1, y + 13);
        g.drawUTF8(vx, y + 10, value);
        g.setMaxClipWindow();
      }
    }
    g.setDrawColor(1);
    if (sel && menu.editing) g.drawFrame(0, y, labelRight + 1, 13);
  }

  // Scroll bar.
  if (g_itemCount > Rows) {
    int h = 52;
    int bh = max(6, h * Rows / g_itemCount);
    int by = 12 + (h - bh) * menu.top / max(1, g_itemCount - Rows);
    g.drawVLine(126, 12, h);
    g.drawBox(125, by, 3, bh);
  }
}

static bool menuDraw(uint32_t now) {
  if (!menu.open) return false;
  if (!menu.lock) menu.lock = xSemaphoreCreateMutex();
  if (xSemaphoreTake(menu.lock, pdMS_TO_TICKS(20)) != pdTRUE) return true;
  U8G2 &g = vfd.g;
  if (menu.screen == S_TOP) drawCarousel(g, now);
  else if (menu.screen == S_RSEARCH) drawWheel(g, now);
  else drawList(g, now);
  xSemaphoreGive(menu.lock);
  return true;
}
