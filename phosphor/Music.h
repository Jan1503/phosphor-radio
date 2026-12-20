// Music from a DLNA / UPnP media server on the network (MiniDLNA, Gerbera, Jellyfin's DLNA plugin, a NAS's
// media server): browse its folders, play a track and the ones after it, shuffle.
//
//   Finding the server: SSDP (an M-SEARCH to 239.255.255.250:1900 for MediaServer devices; the answers name
//   their description XML), or an address typed on the web page ("192.168.1.5:8200" tries /rootDesc.xml,
//   MiniDLNA's). The description gives the ContentDirectory's control URL, which is all we keep (NVS
//   "music"/"ctl", "name").
//   Browsing: SOAP Browse(ObjectID, BrowseDirectChildren, start, 40) -> DIDL-Lite (XML escaped inside the
//   SOAP answer, so unescaped twice): containers (folders) and items (tracks with title, artist, album,
//   duration, the file's URL, the album art's URL). One page of 40 at a time, in PSRAM; "More" pages on.
//   Playing: the radio's decoder plays the file's URL (radio.playTrack: no reconnects, no "last station");
//   at its end Radio::watch calls back here and the next track of the queue starts. The queue is the
//   tracks of the folder the track was chosen in (the next page is fetched when it runs out), in order or
//   shuffled. The album art goes to the cover picture as AirPlay's does.
//   Search: the ContentDirectory's Search (title, artist or album contains the words); the hits are a
//   folder of tracks like any other (id "?words").
//   Podcasts: RSS feeds (NVS "music"/"pods", name TAB url lines, up to 12) are folders too: "#pod" lists
//   them, "#pod:N" the episodes of feed N (newest first, from the enclosures), HTTP or HTTPS, redirects
//   followed. So they play, page, shuffle and resume as the server's tracks do; no server is needed.
//   Resume: what plays is noted in NVS (the folder, its page, the track's URL, the second; the second every
//   30 s): after a power cut or a reset the track goes on where it was. After a stop, a click goes on from
//   there too. The alarm can wake with the folder that played last.
//   A task of its own (CPU 0) does the network work; the menu and the web page only send it commands.
#pragma once
#include <WiFiClientSecure.h>

static const int MusicPage = 40;
static const int MusicIdLen = 96, MusicTitleLen = 80, MusicTagLen = 48, MusicArtLen = 300;
static const int FeedMax = 12, FeedUrlLen = 300;

struct MEntry {
  char id[MusicIdLen];
  char title[MusicTitleLen];
  char artist[MusicTagLen];
  char album[MusicTagLen];
  char url[TrackUrlLen];     // tracks: the file
  char art[MusicArtLen];     // the album art, if the server has one
  uint32_t durS;
  bool folder;
  char kind;                // folders: r = an artist, a = an album, p = a playlist, else 0
};

struct MServer {
  char name[48];
  char ctl[160];
};

struct MFeed {
  char name[48];
  char url[FeedUrlLen];
};

#include "Tidal.h"

struct Music {
  // The server.
  char ctl[160] = "";               // the ContentDirectory's control URL ("" = none chosen yet)
  char serverName[48] = "";
  MServer *found = nullptr;         // servers found by the last search (PSRAM)
  volatile int foundCount = 0;
  volatile bool searching = false;
  char error[64] = "";

  // The folder shown (menu and web page share it).
  MEntry *list = nullptr;           // PSRAM, MusicPage entries
  volatile int count = 0;
  int total = 0, start = 0;
  char listId[MusicIdLen] = "0";
  char listTitle[48] = "Music";
  volatile bool loading = false;
  volatile uint32_t listGen = 0;    // counts up with each new page (the menu puts its cursor back to the top)
  struct Crumb { char id[MusicIdLen]; char title[48]; int start; int sel; };
  static const int MaxDepth = 10;
  Crumb path[MaxDepth];
  int depth = 0;
  char oldTitle[48] = "";            // what a new search replaces, should that fail
  int oldDepth = 0;
  volatile bool pushed = false;       // a folder is being opened: its crumb goes again if that fails
  int restoreSel = -1;              // after going up: where the cursor was

  // The queue.
  MEntry *q = nullptr;              // PSRAM, MusicPage entries
  int qCount = 0, qPos = -1;
  uint8_t order[MusicPage];
  char qId[MusicIdLen] = "";
  int qStart = 0, qTotal = 0;
  bool shuffle = false;
  int failures = 0;                 // tracks in a row that would not play: stop after 3
  char qTitle[48] = "";
  MEntry now;                       // what plays
  volatile bool hasNow = false;

  // Podcasts.
  MFeed *feeds = nullptr;           // PSRAM, FeedMax
  volatile int feedCount = 0;
  volatile bool feedAdding = false;
  char pendingFeed[FeedUrlLen] = "";

  // Resume (NVS "music"/r*).
  bool savedOn = false;             // NVS says "playing"
  uint32_t savedAt = 0, lastPos = 0, resumePos = 0;
  bool haveLast = false;            // a folder played before (the alarm can play it)

  QueueHandle_t cmds = nullptr;
  enum Op : uint8_t { M_SEARCH, M_BROWSE, M_NEXT, M_PREV, M_PLAY, M_ENDED, M_ADDRESS, M_AGAIN, M_RESUME, M_FEEDADD,
                   M_TCRED, M_TLOGIN, M_TLOGOUT };
  struct Cmd { uint8_t op; int a, b; char s[MusicIdLen]; };
  SemaphoreHandle_t lock = nullptr;

  bool ready() const { return ctl[0] != 0; }
  /** The list shown is the podcasts or Tidal (or a folder of theirs): it needs no server. */
  bool inPods() const { return listId[0] == '#'; }
  bool inTidal() const { return Tidal::isFolder(listId); }

  void begin() {
    if (!psramFound()) return;
    list = (MEntry *)heap_caps_calloc(MusicPage, sizeof(MEntry), MALLOC_CAP_SPIRAM);
    listGen = esp_random() | 1;                          // a web page that outlives a restart must not take it for its old list
    q = (MEntry *)heap_caps_calloc(MusicPage, sizeof(MEntry), MALLOC_CAP_SPIRAM);
    found = (MServer *)heap_caps_calloc(8, sizeof(MServer), MALLOC_CAP_SPIRAM);
    feeds = (MFeed *)heap_caps_calloc(FeedMax, sizeof(MFeed), MALLOC_CAP_SPIRAM);
    lock = xSemaphoreCreateMutex();
    cmds = xQueueCreate(6, sizeof(Cmd));
    if (!list || !q || !found || !feeds || !lock || !cmds) return;
    loadFeeds();
    tidal.begin();
    Preferences p;
    p.begin("music", true);
    snprintf(ctl, sizeof ctl, "%s", p.getString("ctl", "").c_str());
    snprintf(serverName, sizeof serverName, "%s", p.getString("name", "").c_str());
    shuffle = p.getBool("shuf", false);
    haveLast = p.getString("rId", "").length() > 0;
    p.end();
    // 12 KB: HTTPS (a podcast feed) runs in here.
    xTaskCreatePinnedToCore([](void *self) { ((Music *)self)->run(); }, "music", 12288, this, 1, nullptr, 0);
  }

  // ---- commands (menu, web page, radio task) ----

  void send(uint8_t op, int a = 0, int b = 0, const char *s = "") {
    if (!cmds) return;
    Cmd c;
    c.op = op; c.a = a; c.b = b;
    snprintf(c.s, sizeof c.s, "%s", s);
    xQueueSend(cmds, &c, 0);
  }
  /** Looks for servers on the network. */
  void search() { if (!searching) { searching = true; foundCount = 0; send(M_SEARCH); } }
  /** A server by its address ("host:port" or the description's URL), typed on the web page. */
  void address(const char *a) { searching = true; send(M_ADDRESS, 0, 0, a); }
  void chooseServer(int i) {
    if (i < 0 || i >= foundCount) return;
    setServer(found[i].name, found[i].ctl);
    home();
  }
  /** The server's top folder. */
  void home() {
    if (!ready() && inPods()) { if (inTidal()) openTidal(0); else openPods(0); return; }
    depth = 0;
    snprintf(listTitle, sizeof listTitle, "%s", serverName[0] ? serverName : "Music");
    browse("0", 0);
  }
  /** Notes the list shown, to come back to it (hold, "up"). */
  void pushCrumb(int menuSel) {
    if (depth >= MaxDepth) return;
    Crumb &c = path[depth++];
    snprintf(c.id, sizeof c.id, "%s", listId);
    snprintf(c.title, sizeof c.title, "%s", listTitle);
    c.start = start;
    c.sel = max(0, menuSel);
    pushed = true;
  }
  /** Opens folder i of the list shown. */
  void open(int i, int menuSel) {
    if (i < 0 || i >= count || !list[i].folder || loading) return;
    pushCrumb(menuSel);
    snprintf(listTitle, sizeof listTitle, "%s", list[i].title);
    browse(list[i].id, 0);
  }
  /** One folder up; false at the top. */
  bool up() {
    if (depth == 0 || loading) return false;
    Crumb &c = path[--depth];
    snprintf(listTitle, sizeof listTitle, "%s", c.title);
    restoreSel = c.sel;
    browse(c.id, c.start);
    return true;
  }
  void page(int d) {
    int s = start + d * MusicPage;
    if (s < 0 || s >= total || loading) return;
    browse(listId, s);
  }
  void browse(const char *id, int from, bool orTracks = false) {
    loading = true;
    send(M_BROWSE, from, orTracks, id);
  }
  /** Plays track i of the list shown, and the folder's tracks after it (shuffled: all of them, i first). */
  void play(int i) { send(M_PLAY, i, 0); }
  /** All tracks of the folder shown, from the first (or shuffled). */
  void playAll(bool shuffled) { send(M_PLAY, -1, shuffled ? 1 : 0); }
  void next() { send(M_NEXT); }
  /** The track that played, on from where it stopped (from its start if it had ended). */
  void again() { send(M_AGAIN); }
  // A search's id: "?<kind>:<words>" on the server, "#tdl:?<kind>:<words>" on Tidal; kind r artists, a albums, t tracks.
  static bool isSearch(const char *id) { return id[0] == '?' || !strncmp(id, "#tdl:?", 6); }
  static const char *afterMark(const char *id) { return id + (id[0] == '?' ? 1 : 6); }
  static char searchKind(const char *id) { const char *q = afterMark(id); return (*q == 'r' || *q == 'a') && q[1] == ':' ? *q : 't'; }
  static const char *searchWords(const char *id) { const char *q = afterMark(id); return *q && q[1] == ':' ? q + 2 : q; }
  /** The list mixes artists: an album needs its artist's name next to it. */
  bool mixed() const { return isSearch(listId) || !strcmp(listId, "#tdl:alb"); }
  enum Where : uint8_t { W_HERE, W_SERVER, W_TIDAL };
  /** Artists, albums or tracks (title, artist or album) with the words, on the server or Tidal (W_HERE: where the list
      shown is from); a folder below this one. A search after a search takes its place. kind 0: artists, or tracks if
      there is none. */
  void find(const char *words, uint8_t where = W_HERE, char kind = 0) {
    bool td = where == W_HERE ? inTidal() : where == W_TIDAL;
    if (loading || !words[0]) return;
    if (td ? !tidal.linked() : !ready()) { snprintf(error, sizeof error, td ? "not logged in at Tidal" : "no server chosen"); return; }
    snprintf(oldTitle, sizeof oldTitle, "%s", listTitle);
    oldDepth = depth;
    if (!ready() && !inPods()) depth = 0;                  // nothing open yet: nothing to go back to
    else if (!leaveSearch()) pushCrumb(-1);
    snprintf(listTitle, sizeof listTitle, "\"%s\"", words);
    char id[MusicIdLen];
    snprintf(id, sizeof id, "%s?%c:%s", td ? "#tdl:" : "", kind == 'a' || kind == 't' ? kind : 'r', words);
    browse(id, 0, kind == 0);
  }
  /** In a search, or in a folder opened from one: back to where the search was started. */
  bool leaveSearch() {
    for (int i = 0; i < depth; i++) if (isSearch(path[i].id)) { depth = i; return true; }
    return isSearch(listId);
  }
  /** The podcasts (below the server's top folder, or on their own without a server). */
  void openPods(int menuSel) { openOwn("#pod", "Podcasts", menuSel); }
  /** Tidal's folders (Tidal.h), in the same places as the podcasts. */
  void openTidal(int menuSel) { openOwn("#tdl", "Tidal", menuSel); }
  void openOwn(const char *id, const char *title, int menuSel) {
    if (loading) return;
    bool left = leaveSearch();
    if (!ready()) depth = 0;
    else if (!left && !inPods()) pushCrumb(menuSel);
    else while (depth > 0 && path[depth - 1].id[0] == '#') depth--;   // from deep inside, or from the other one
    snprintf(listTitle, sizeof listTitle, "%s", title);
    browse(id, 0);
  }
  /** A feed by its URL: fetched once for its name, then kept. */
  void addFeed(const char *u) {
    if (feedAdding || !u[0]) return;
    snprintf(pendingFeed, sizeof pendingFeed, "%s", u);
    feedAdding = true;
    send(M_FEEDADD);
  }
  void removeFeed(int i) {
    if (i < 0 || i >= feedCount) return;
    memmove(&feeds[i], &feeds[i + 1], (feedCount - i - 1) * sizeof(MFeed));
    feedCount--;
    saveFeeds();
    if (!strcmp(listId, "#pod")) browse("#pod", 0);
  }
  /** At the start: the track that played when the board went off goes on. false: nothing to resume. */
  bool resumeAtStart() {
    if (!cmds) return false;
    Preferences p;
    p.begin("music", true);
    bool on = p.getUChar("rOn", 0) != 0;
    p.end();
    if (!on) return false;
    // After a crash the track may be the cause: not again (Radio::resume does the same for a station).
    esp_reset_reason_t why = esp_reset_reason();
    if (why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT) return true;
    send(M_RESUME, 0);
    return true;
  }
  /** The alarm: the folder that played last, from its start (shuffled if shuffle is on). */
  bool alarmPlay() {
    if (!cmds || !haveLast) return false;
    send(M_RESUME, 1);
    return true;
  }
  /** Forgets the server (the menu then searches again). */
  void forget() {
    ctl[0] = 0; serverName[0] = 0; count = 0; depth = 0; foundCount = 0;
    listGen++;
    Preferences p;
    p.begin("music", false);
    p.remove("ctl");
    p.remove("name");
    p.end();
  }
  void prev() { send(M_PREV); }
  void setShuffle(bool on) {
    shuffle = on;
    Preferences p;
    p.begin("music", false);
    p.putBool("shuf", on);
    p.end();
  }

  // ---- the task ----

  void run() {
    for (;;) {
      Cmd c;
      if (xQueueReceive(cmds, &c, pdMS_TO_TICKS(1000)) != pdTRUE) { tick(); continue; }
      switch (c.op) {
        case M_SEARCH: doSearch(); searching = false; break;
        case M_ADDRESS: doAddress(c.s); searching = false; break;
        case M_BROWSE: doBrowse(c.s, c.a, c.b != 0); loading = false; break;
        case M_PLAY: doPlay(c.a, c.b != 0); break;
        case M_NEXT: step(1, false); break;
        case M_PREV: step(-1, false); break;
        case M_ENDED: step(1, true); break;
        case M_AGAIN:
          if (hasNow) startTrack(resumePos + 5 < now.durS || !now.durS ? resumePos : 0);
          break;
        case M_RESUME: doResume(c.a != 0); break;
        case M_FEEDADD: doAddFeed(); feedAdding = false; break;
        case M_TCRED: tidal.takeCredentials(); break;
        case M_TLOGIN: tidal.login(); tidal.busy = false; break;
        case M_TLOGOUT: tidal.logout(); break;
      }
      tick();
      if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
    }
  }

  void setServer(const char *name, const char *c) {
    snprintf(serverName, sizeof serverName, "%s", name);
    snprintf(ctl, sizeof ctl, "%s", c);
    Preferences p;
    p.begin("music", false);
    p.putString("ctl", ctl);
    p.putString("name", serverName);
    p.end();
  }

  // SSDP: who is a media server? Answers come for ~3 s, to the port we asked from.
  void doSearch() {
    error[0] = 0;
    WiFiUDP udp;
    if (!udp.begin(0)) { snprintf(error, sizeof error, "no UDP socket"); return; }
    static const char Msg[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                              "ST: urn:schemas-upnp-org:device:MediaServer:1\r\n\r\n";
    String locs[8];
    int nLoc = 0;
    for (int round = 0; round < 2; round++) {
      udp.beginPacket(IPAddress(239, 255, 255, 250), 1900);
      udp.write((const uint8_t *)Msg, sizeof Msg - 1);
      udp.endPacket();
      uint32_t t0 = millis();
      while (millis() - t0 < 1600) {
        int n = udp.parsePacket();
        if (n <= 0) { delay(20); continue; }
        char buf[600];
        n = udp.read(buf, sizeof buf - 1);
        if (n <= 0) continue;
        buf[n] = 0;
        String s = buf, low = s;
        low.toLowerCase();
        int at = low.indexOf("\nlocation:");
        if (at < 0) continue;
        int e = s.indexOf('\r', at + 10);
        String loc = s.substring(at + 10, e < 0 ? s.length() : e);
        loc.trim();
        bool dup = false;
        for (int i = 0; i < nLoc; i++) if (locs[i] == loc) dup = true;
        if (!dup && nLoc < 8) locs[nLoc++] = loc;
      }
    }
    udp.stop();
    int n = 0;
    for (int i = 0; i < nLoc && n < 8; i++)
      if (describe(locs[i].c_str(), found[n])) n++;
    foundCount = n;
    Serial.printf("[music] %d server(s) found (%d answers)\n", n, nLoc);
    if (!n) snprintf(error, sizeof error, "no media server found");
    // Only one: take it at once.
    if (n == 1 && !ready()) { setServer(found[0].name, found[0].ctl); home(); }
  }

  void doAddress(const char *a) {
    error[0] = 0;
    String u = a;
    u.trim();
    if (!u.startsWith("http://")) u = "http://" + u;
    if (u.indexOf('/', 7) < 0) u += "/rootDesc.xml";
    if (describe(u.c_str(), found[0])) {
      foundCount = 1;
      setServer(found[0].name, found[0].ctl);
      home();
    } else if (!error[0]) {
      snprintf(error, sizeof error, "no media server at %s", a);
    }
  }

  /** Reads a device description: its name and the ContentDirectory's control URL. */
  bool describe(const char *loc, MServer &out) {
    size_t len = 0;
    char *x = fetch(loc, nullptr, len);
    if (!x) return false;
    String name = tag(x, "friendlyName");
    String base = tag(x, "URLBase");
    char *cd = strstr(x, "service:ContentDirectory:");
    String c = cd ? tag(cd, "controlURL") : "";
    free(x);
    if (!c.length()) return false;
    if (!c.startsWith("http")) {
      // Relative to URLBase, else to the description's own host.
      String root = base.length() ? base : String(loc);
      int slash = root.indexOf('/', 7);
      if (slash > 0) root = root.substring(0, slash);
      if (root.endsWith("/")) root.remove(root.length() - 1);
      c = root + (c.startsWith("/") ? "" : "/") + c;
    }
    snprintf(out.name, sizeof out.name, "%s", name.length() ? name.c_str() : "Media server");
    snprintf(out.ctl, sizeof out.ctl, "%s", c.c_str());
    Serial.printf("[music] %s: %s\n", out.name, out.ctl);
    return true;
  }

  /**
   * GET (body null) or SOAP POST (action: Browse, Search); the answer whole, in PSRAM, 0-terminated (at
   * most max bytes: a longer one is cut); the caller frees it. A GET follows redirects, also from HTTP to
   * HTTPS (a feed): HTTPClient alone would keep the first connection's kind.
   */
  char *fetch(const char *url, const char *body, size_t &len, const char *action = "Browse", size_t Max = 512 * 1024) {
    String u = url;
    for (int hop = 0; hop < 6; hop++) {
      bool tls = u.startsWith("https://");
      if (tls && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 24000) { snprintf(error, sizeof error, "too little memory for HTTPS"); return nullptr; }
      WiFiClient plain;
      WiFiClientSecure secure;
      if (tls) secure.setInsecure();   // public feeds: nothing to protect, and no certificate store here
      HTTPClient http;
      http.setTimeout(8000);
      http.setConnectTimeout(5000);
      http.useHTTP10(true);
      http.setUserAgent(body ? "phosphor/" FW_VERSION " UPnP/1.0" : "phosphor/" FW_VERSION);
      if (!http.begin(tls ? (WiFiClient &)secure : plain, u)) { snprintf(error, sizeof error, "bad address"); return nullptr; }
      int code;
      if (body) {
        http.addHeader("Content-Type", "text/xml; charset=\"utf-8\"");
        char sa[80];
        snprintf(sa, sizeof sa, "\"urn:schemas-upnp-org:service:ContentDirectory:1#%s\"", action);
        http.addHeader("SOAPAction", sa);
        code = http.POST((uint8_t *)body, strlen(body));
      } else {
        static const char *Keys[] = {"Location"};
        http.collectHeaders(Keys, 1);
        code = http.GET();
      }
      if (!body && (code == 301 || code == 302 || code == 303 || code == 307 || code == 308)) {
        String loc = http.header("Location");
        http.end();
        if (!loc.length()) break;
        if (loc.startsWith("/")) {
          int slash = u.indexOf('/', u.indexOf("//") + 2);
          loc = (slash > 0 ? u.substring(0, slash) : u) + loc;
        }
        u = loc;
        continue;
      }
      if (code != 200) {
        snprintf(error, sizeof error, code < 0 ? "server not reachable" : "server says %d", code);
        http.end();
        return nullptr;
      }
      return readBody(http, len, Max);
    }
    snprintf(error, sizeof error, "too many redirects");
    return nullptr;
  }

  char *readBody(HTTPClient &http, size_t &len, size_t Max) {
    size_t cap = min<size_t>(64 * 1024, Max);
    char *buf = (char *)heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM);
    len = 0;
    WiFiClient *s = http.getStreamPtr();
    uint32_t last = millis();
    while (buf && (http.connected() || s->available()) && millis() - last < 8000) {
      int a = s->available();
      if (a <= 0) { delay(5); continue; }
      if (len >= Max) break;
      if (len + a > cap) {
        if (cap >= Max) break;
        cap = min(Max, cap * 2);
        char *nb = (char *)heap_caps_realloc(buf, cap + 1, MALLOC_CAP_SPIRAM);
        if (!nb) break;
        buf = nb;
      }
      len += s->read((uint8_t *)buf + len, min<size_t>(a, cap - len));
      last = millis();
    }
    http.end();
    if (!buf) { snprintf(error, sizeof error, "no memory"); return nullptr; }
    buf[len] = 0;
    return buf;
  }

  // ---- XML, the simple way (the answers are small and well formed) ----

  /** The text of the first <name>...</name> (any prefix: <dc:title>), unescaped. */
  static String tag(const char *x, const char *name, const char *end = nullptr) {
    String open = String(name);
    const char *p = x;
    while ((p = strstr(p, open.c_str())) && (!end || p < end)) {
      // Preceded by '<' or ':' (a prefix), followed by '>' or ' '.
      char before = p > x ? p[-1] : 0, after = p[open.length()];
      if ((before == '<' || before == ':') && (after == '>' || after == ' ')) {
        const char *gt = strchr(p, '>');
        if (!gt || (end && gt >= end)) return "";
        if (gt[-1] == '/') return "";                   // <tag/>
        if (!strncmp(gt + 1, "<![CDATA[", 9)) {           // as it is, up to "]]>"
          const char *e = strstr(gt + 10, "]]>");
          if (!e || (end && e > end)) return "";
          String t = String(gt + 10).substring(0, e - gt - 10);
          t.trim();
          return t;
        }
        const char *close = strstr(gt + 1, "</");
        if (!close || (end && close > end)) return "";
        return unescape(String(gt + 1).substring(0, close - gt - 1));
      }
      p += open.length();
    }
    return "";
  }
  /** An attribute of the element starting at p: name="value". */
  static String attr(const char *p, const char *name) {
    const char *gt = strchr(p, '>');
    for (char quote : {'"', '\''}) {
      String n = String(" ") + name + "=" + quote;
      const char *a = strstr(p, n.c_str());
      if (!a || (gt && a > gt)) continue;
      a += n.length();
      const char *e = strchr(a, quote);
      return e ? unescape(String(a).substring(0, e - a)) : "";
    }
    return "";
  }
  static String unescape(const String &s) {
    if (s.indexOf('&') < 0) return s;
    String o;
    o.reserve(s.length());
    for (size_t i = 0; i < s.length(); i++) {
      if (s[i] != '&') { o += s[i]; continue; }
      int semi = s.indexOf(';', i);
      if (semi < 0 || semi - i > 8) { o += '&'; continue; }
      String e = s.substring(i + 1, semi);
      if (e == "lt") o += '<';
      else if (e == "gt") o += '>';
      else if (e == "amp") o += '&';
      else if (e == "quot") o += '"';
      else if (e == "apos") o += '\'';
      else if (e.startsWith("#")) {
        uint32_t cp = e.startsWith("#x") ? strtoul(e.c_str() + 2, nullptr, 16) : strtoul(e.c_str() + 1, nullptr, 10);
        // As UTF-8.
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | cp >> 12); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
      } else { o += '&'; continue; }
      i = semi;
    }
    return o;
  }
  static String xmlEscape(const char *s) {
    String o;
    for (; *s; s++) {
      if (*s == '&') o += "&amp;";
      else if (*s == '<') o += "&lt;";
      else if (*s == '>') o += "&gt;";
      else o += *s;
    }
    return o;
  }
  /** "H:MM:SS.mmm", "MM:SS" or seconds -> seconds. */
  static uint32_t hms(const String &d) {
    int h = 0, m = 0, s = 0;
    int n = sscanf(d.c_str(), "%d:%d:%d", &h, &m, &s);
    if (n == 3) return h * 3600 + m * 60 + s;
    if (n == 2) return h * 60 + m;
    if (n == 1) return h;
    return 0;
  }

  char searchIn[8] = "0";            // the server's folder the search shown looks in

  /** Browse: one page of a folder into out (at most max entries); -1 on failure, else the count. */
  int browseInto(const char *id, int from, MEntry *out, int max, int &totalOut) {
    if (!strcmp(id, "#pod")) return feedList(from, out, max, totalOut);
    if (!strncmp(id, "#pod:", 5)) return episodes(atoi(id + 5), from, out, max, totalOut);
    if (Tidal::isFolder(id)) {
      int n = tidal.browse(id, from, out, max, totalOut);
      if (n < 0) snprintf(error, sizeof error, "%s", tidal.error);
      return n;
    }
    if (!ready()) { snprintf(error, sizeof error, "no server chosen"); return -1; }
    char body[1500];
    if (id[0] == '?') {
      // Tracks with each word in the title, the artist or the album, so "artist title" finds it too; albums with each
      // word in the title or the artist; artists by name (quotes would end the string).
      String w = searchWords(id);
      char kind = searchKind(id);
      w.replace("\"", "");
      w.replace("\\", "");
      w.trim();
      String crit = String("upnp:class derivedfrom \"") +
                    (kind == 'r' ? "object.container.person" : kind == 'a' ? "object.container.album" : "object.item.audioItem") + "\"";
      for (int k = 0; k < 4 && w.length(); k++) {
        int sp = k < 3 ? w.indexOf(' ') : -1;              // from the fourth on they stay together
        String one = sp < 0 ? w : w.substring(0, sp);
        w = sp < 0 ? "" : w.substring(sp + 1);
        w.trim();
        crit += " and (dc:title contains \"" + one + "\"";
        if (kind != 'r') crit += " or upnp:artist contains \"" + one + "\"";
        if (kind == 't') crit += " or upnp:album contains \"" + one + "\"";
        crit += ")";
      }
      // MiniDLNA lists an artist once more in every genre: its own folders "Artist" (1$6) and "Album" (1$7) have each
      // once. A server without them refuses, then everywhere.
      if (from == 0) strcpy(searchIn, kind == 'r' ? "1$6" : kind == 'a' ? "1$7" : "0");
      for (;;) {
      snprintf(body, sizeof body,
               "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
               "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:Search "
               "xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><ContainerID>%s</ContainerID>"
               "<SearchCriteria>%s</SearchCriteria><Filter>*</Filter><StartingIndex>%d</StartingIndex>"
               "<RequestedCount>%d</RequestedCount><SortCriteria></SortCriteria></u:Search></s:Body></s:Envelope>",
               searchIn, xmlEscape(crit.c_str()).c_str(), from, max);
        int n = parseDidl(body, "Search", out, max, totalOut);
        if (n >= 0 || from > 0 || !strcmp(searchIn, "0")) return n;
        strcpy(searchIn, "0");
        error[0] = 0;
      }
    }
    snprintf(body, sizeof body,
             "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:Browse "
             "xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><ObjectID>%s</ObjectID>"
             "<BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter><StartingIndex>%d</StartingIndex>"
             "<RequestedCount>%d</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>",
             xmlEscape(id).c_str(), from, max);
    return parseDidl(body, "Browse", out, max, totalOut);
  }

  /** Sends a SOAP request, reads the DIDL-Lite answer into out. */
  int parseDidl(const char *body, const char *action, MEntry *out, int max, int &totalOut) {
    size_t len = 0;
    char *x = fetch(ctl, body, len, action);
    if (!x) return -1;
    totalOut = tag(x, "TotalMatches").toInt();
    // The DIDL-Lite document, escaped once more inside <Result>.
    String didl = tag(x, "Result");
    free(x);
    int n = 0;
    const char *d = didl.c_str();
    const char *p = d;
    while (n < max) {
      const char *c = strstr(p, "<container"), *it = strstr(p, "<item");
      if (!c && !it) break;
      bool folder = c && (!it || c < it);
      const char *el = folder ? c : it;
      const char *end = strstr(el, folder ? "</container>" : "</item>");
      if (!end) break;
      MEntry &e = out[n];
      memset(&e, 0, sizeof e);
      e.folder = folder;
      snprintf(e.id, sizeof e.id, "%s", attr(el, "id").c_str());
      snprintf(e.title, sizeof e.title, "%s", tag(el, "title", end).c_str());
      if (folder) {
        String cls = tag(el, "class", end);
        e.kind = cls.indexOf("musicArtist") >= 0 ? 'r' : cls.indexOf("musicAlbum") >= 0 ? 'a' : 0;
        if (e.kind == 'a') {
          snprintf(e.artist, sizeof e.artist, "%s", tag(el, "artist", end).c_str());
          snprintf(e.art, sizeof e.art, "%s", tag(el, "albumArtURI", end).c_str());
        }
      } else {
        String artist = tag(el, "artist", end);
        if (!artist.length()) artist = tag(el, "creator", end);
        snprintf(e.artist, sizeof e.artist, "%s", artist.c_str());
        snprintf(e.album, sizeof e.album, "%s", tag(el, "album", end).c_str());
        snprintf(e.art, sizeof e.art, "%s", tag(el, "albumArtURI", end).c_str());
        // The first <res> with sound (a server may offer transcoded copies after it).
        const char *r = el;
        while ((r = strstr(r, "<res")) && r < end) {
          String pi = attr(r, "protocolInfo");
          if (!pi.length() || pi.indexOf("audio") >= 0) {
            const char *gt = strchr(r, '>');
            const char *cl = gt ? strstr(gt, "</res>") : nullptr;
            if (gt && cl && cl < end) {
              String u = unescape(String(gt + 1).substring(0, cl - gt - 1));
              u.trim();
              if (u.length() < TrackUrlLen) {
                snprintf(e.url, sizeof e.url, "%s", u.c_str());
                e.durS = hms(attr(r, "duration"));
                break;
              }
            }
          }
          r += 4;
        }
        if (!e.url[0]) { p = end; continue; }   // nothing we can play (a picture, a video, a URL too long)
      }
      // A search finds a track once in every view of the server (folders, artist, album): once is enough.
      bool dup = false;
      for (int k = 0; k < n && !folder; k++) if (!out[k].folder && !strcmp(out[k].url, e.url)) dup = true;
      if (folder && e.kind == 'r') for (int k = 0; k < n; k++) if (out[k].kind == 'r' && !strcmp(out[k].title, e.title)) dup = true;
      if (e.id[0] && !dup) n++;
      p = end;
    }
    return n;
  }

  // ---- podcasts ----

  void loadFeeds() {
    feedCount = 0;
    Preferences p;
    p.begin("music", true);
    String text = p.getString("pods", "");
    p.end();
    int at = 0;
    while (at < (int)text.length() && feedCount < FeedMax) {
      int nl = text.indexOf('\n', at);
      if (nl < 0) nl = text.length();
      String line = text.substring(at, nl);
      at = nl + 1;
      int tab = line.indexOf('\t');
      if (tab <= 0) continue;
      snprintf(feeds[feedCount].name, sizeof feeds[0].name, "%s", line.substring(0, tab).c_str());
      snprintf(feeds[feedCount].url, sizeof feeds[0].url, "%s", line.substring(tab + 1).c_str());
      feedCount++;
    }
  }
  void saveFeeds() {
    String text;
    for (int i = 0; i < feedCount; i++) { text += feeds[i].name; text += '\t'; text += feeds[i].url; text += '\n'; }
    Preferences p;
    p.begin("music", false);
    p.putString("pods", text);
    p.end();
  }

  void doAddFeed() {
    error[0] = 0;
    String u = pendingFeed;
    u.trim();
    if (!u.startsWith("http")) u = "https://" + u;
    if (feedCount >= FeedMax) { snprintf(error, sizeof error, "%d podcasts at most", FeedMax); return; }
    if (u.length() >= FeedUrlLen) { snprintf(error, sizeof error, "feed URL too long"); return; }
    for (int i = 0; i < feedCount; i++) if (u == feeds[i].url) { snprintf(error, sizeof error, "already there"); return; }
    size_t len = 0;
    char *x = fetch(u.c_str(), nullptr, len, "", 96 * 1024);   // the name is at the top
    if (!x) return;
    if (!strstr(x, "<rss") && !strstr(x, "<channel")) { free(x); snprintf(error, sizeof error, "not a podcast feed"); return; }
    String name = tag(x, "title");
    free(x);
    for (char &c : name) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    MFeed &f = feeds[feedCount];
    snprintf(f.name, sizeof f.name, "%s", name.length() ? name.c_str() : "Podcast");
    snprintf(f.url, sizeof f.url, "%s", u.c_str());
    feedCount++;
    saveFeeds();
    Serial.printf("[music] podcast %s: %s\n", f.name, f.url);
    toast(f.name);
    if (!strcmp(listId, "#pod")) doBrowse("#pod", 0);
  }

  int feedList(int from, MEntry *out, int max, int &totalOut) {
    int n = 0;
    for (int i = from; i < feedCount && n < max; i++, n++) {
      MEntry &e = out[n];
      memset(&e, 0, sizeof e);
      e.folder = true;
      snprintf(e.id, sizeof e.id, "#pod:%d", i);
      snprintf(e.title, sizeof e.title, "%s", feeds[i].name);
    }
    totalOut = feedCount;
    if (!feedCount) snprintf(error, sizeof error, "no podcasts yet (web page)");
    return n;
  }

  /** The episodes of feed fi with an audio enclosure, newest first as the feed has them. */
  int episodes(int fi, int from, MEntry *out, int max, int &totalOut) {
    if (fi < 0 || fi >= feedCount) { snprintf(error, sizeof error, "no such podcast"); return -1; }
    size_t len = 0;
    char *x = fetch(feeds[fi].url, nullptr, len, "", 1536 * 1024);   // a feed with years of episodes is big
    if (!x) return -1;
    const char *first = strstr(x, "<item");
    // The show's picture: <itunes:image href> or <image><url> before the first episode.
    String chArt;
    const char *im = strstr(x, "<itunes:image");
    if (im && (!first || im < first)) chArt = attr(im, "href");
    if (!chArt.length()) {
      const char *ib = strstr(x, "<image>");
      if (ib && (!first || ib < first)) chArt = tag(ib, "url", first);
    }
    int idx = 0, n = 0;
    for (const char *p = first; p;) {
      const char *end = strstr(p, "</item>");
      if (!end) break;
      const char *enc = strstr(p, "<enclosure");
      if (enc && enc < end) {
        String u = attr(enc, "url"), type = attr(enc, "type");
        u.trim();
        if (u.length() && u.length() < TrackUrlLen && type.indexOf("video") < 0) {
          if (idx >= from && n < max) {
            MEntry &e = out[n++];
            memset(&e, 0, sizeof e);
            snprintf(e.id, sizeof e.id, "#ep:%d:%d", fi, idx);
            snprintf(e.title, sizeof e.title, "%s", tag(p, "title", end).c_str());
            snprintf(e.album, sizeof e.album, "%s", feeds[fi].name);   // the show, where the station's name goes
            snprintf(e.url, sizeof e.url, "%s", u.c_str());
            const char *ii = strstr(p, "<itunes:image");
            String art = ii && ii < end ? attr(ii, "href") : "";
            if (!art.length()) art = chArt;
            if (art.length() < MusicArtLen) snprintf(e.art, sizeof e.art, "%s", art.c_str());
            e.durS = hms(tag(p, "duration", end));
          }
          idx++;
        }
      }
      p = strstr(end, "<item");
    }
    free(x);
    totalOut = idx;
    Serial.printf("[music] podcast %s: %d episodes\n", feeds[fi].name, idx);
    return n;
  }

  /** orTracks: an artist search that finds nobody becomes one for tracks. */
  void doBrowse(const char *id, int from, bool orTracks = false) {
    bool deeper = pushed;
    pushed = false;
    error[0] = 0;
    MEntry *tmp = (MEntry *)heap_caps_malloc(sizeof(MEntry) * MusicPage, MALLOC_CAP_SPIRAM);
    if (!tmp) { snprintf(error, sizeof error, "no memory"); return; }
    int tot = 0;
    int n = browseInto(id, from, tmp, MusicPage, tot);
    char tracksId[MusicIdLen];
    if (n == 0 && orTracks && searchKind(id) == 'r') {
      snprintf(tracksId, sizeof tracksId, "%s", id);
      tracksId[afterMark(id) - id] = 't';
      id = tracksId;
      n = browseInto(id, from, tmp, MusicPage, tot);
    }
    if (n >= 0) {
      xSemaphoreTake(lock, portMAX_DELAY);
      memcpy(list, tmp, sizeof(MEntry) * n);
      count = n;
      total = max(tot, from + n);
      start = from;
      snprintf(listId, sizeof listId, "%s", id);
      listGen++;
      xSemaphoreGive(lock);
      Serial.printf("[music] %s: %d of %d from %d\n", id, n, total, from);
    } else {
      Serial.printf("[music] browse %s failed: %s\n", id, error);
      // Not opened: the list shown is still the one before, so the path must not go deeper.
      if (deeper && depth > 0) {
        Crumb &c = path[--depth];
        snprintf(listTitle, sizeof listTitle, "%s", c.title);
        restoreSel = c.sel;
        listGen++;
        toast(error);
      } else if (isSearch(id) && strcmp(id, listId) && oldTitle[0]) {
        snprintf(listTitle, sizeof listTitle, "%s", oldTitle);
        depth = oldDepth;
        listGen++;
        toast(error);
      }
    }
    free(tmp);
  }

  /** The queue from the list shown: its tracks; i = the one chosen (-1: from the start). */
  void doPlay(int i, bool shuffled) {
    xSemaphoreTake(lock, portMAX_DELAY);
    qCount = 0;
    int first = 0;
    for (int k = 0; k < count; k++) {
      if (list[k].folder) continue;
      if (k == i) first = qCount;
      q[qCount++] = list[k];
    }
    snprintf(qId, sizeof qId, "%s", listId);
    snprintf(qTitle, sizeof qTitle, "%s", listTitle);
    qStart = start;
    qTotal = total;
    xSemaphoreGive(lock);
    if (!qCount) { toast("No tracks here"); return; }
    if (shuffled) setShuffle(true);
    else if (i < 0) setShuffle(false);
    failures = 0;
    qPos = makeOrder(i >= 0 ? first : -1);
    startTrack();
  }

  /** The play order: in turn from the chosen track, or shuffled with it first. Returns where to start. */
  int makeOrder(int firstIdx) {
    for (int k = 0; k < qCount; k++) order[k] = k;
    if (!shuffle) return max(0, firstIdx);
    for (int k = qCount - 1; k > 0; k--) { int j = esp_random() % (k + 1); uint8_t t = order[k]; order[k] = order[j]; order[j] = t; }
    if (firstIdx >= 0)
      for (int k = 0; k < qCount; k++) if (order[k] == firstIdx) { order[k] = order[0]; order[0] = firstIdx; break; }
    return 0;
  }

  void startTrack(uint32_t from = 0) {
    if (qPos < 0 || qPos >= qCount) return;
    now = q[order[qPos]];
    hasNow = true;
    String real;                             // Tidal: the address comes now, it would expire in the queue
    if (Tidal::isTrack(now.url)) {
      radio.stop();                          // what played must not end meanwhile and count as this one
#if HAS_RADIO
      // Its connection closed first: two HTTPS connections at once are tight in the internal RAM.
      for (int i = 0; i < 60 && radio.dec && radio.dec->isRunning(); i++) delay(50);
#endif
      if (!tidal.resolve(now.url, real)) {
        Serial.printf("[music] %s: %s\n", now.url, tidal.error);
        snprintf(error, sizeof error, "%s", tidal.error);
        toast(tidal.error);
        radio.trackFailed = true;
        send(M_ENDED);                       // on to the next one; after 3 it stops
        return;
      }
    }
    char t[128];
    if (now.artist[0]) snprintf(t, sizeof t, "%s - %s", now.artist, now.title);
    else snprintf(t, sizeof t, "%s", now.title);
    radio.playTrack(now.album[0] ? now.album : qTitle, now.url, t, now.durS, from, real.c_str());
    lastPos = from;
    resumePos = 0;
    saveState(true, from, true);
    songs.add(t, "Music");
    // The album art as the cover (the decoder in Pictures; a missing one leaves the note symbol).
    pictures.clearCover();
#if HAS_RADIO
    if (now.art[0]) {
      // Once the track plays: a podcast and its picture both on HTTPS, two TLS handshakes at once, left the
      // track without internal RAM and it would not start (06.12.).
      for (int i = 0; i < 80 && radio.playing && radio.music && !audio.live; i++) delay(100);
      size_t len = 0;
      uint8_t *data = pictures.download(String(now.art), len);
      for (int i = 0; i < 2 && !data && Tidal::isTrack(now.url); i++) { delay(400); data = pictures.download(String(now.art), len); }
      if (data) pictures.setCover(data, len);
    }
#endif
  }

  /** On to the next (or previous) track; at the end of the queue the folder's next page, else stop. */
  void step(int d, bool ended) {
    if (!hasNow || qCount == 0) return;
    if (ended) {
      if (radio.trackFailed) {
        if (++failures >= 3) { toast("Tracks will not play"); radio.stop(); failures = 0; return; }
      } else {
        failures = 0;
      }
    }
    int p = qPos + d;
    if (p < 0) p = 0;
    if (p >= qCount) {
      // The next page of the same folder, if there is one (in order; shuffled: only this page).
      if (!shuffle && qStart + MusicPage < qTotal) {
        MEntry *tmp = (MEntry *)heap_caps_malloc(sizeof(MEntry) * MusicPage, MALLOC_CAP_SPIRAM);
        int tot = 0, n = tmp ? browseInto(qId, qStart + MusicPage, tmp, MusicPage, tot) : -1;
        if (n > 0) {
          qCount = 0;
          for (int k = 0; k < n; k++) if (!tmp[k].folder) q[qCount++] = tmp[k];
          qStart += MusicPage;
          qTotal = tot;
          for (int k = 0; k < qCount; k++) order[k] = k;
          free(tmp);
          if (qCount) { qPos = 0; startTrack(); return; }
        } else if (tmp) {
          free(tmp);
        }
      }
      if (ended) { radio.stop(); toast("End of folder"); }
      return;
    }
    qPos = p;
    startTrack();
  }

  // ---- resume ----

  /** Notes what plays (all: the folder and the track too, else only on/off and the second). */
  void saveState(bool on, uint32_t pos, bool all = false) {
    Preferences p;
    p.begin("music", false);
    if (all) {
      p.putString("rId", qId);
      p.putInt("rSt", qStart);
      p.putString("rUrl", now.url);
      p.putString("rTtl", qTitle);
      haveLast = true;
    }
    p.putUChar("rOn", on ? 1 : 0);
    p.putUInt("rPos", pos);
    p.end();
    savedOn = on;
    savedAt = millis();
  }

  /** Every second: the second that plays to NVS every 30 s; a stop or a pause noted at once. */
  void tick() {
    tidal.poll();
    if (!hasNow || g_updateAt) return;   // an update stops the radio: it plays again after the restart
    bool active = radio.music && radio.playing && !radio.paused && radio.source == SRC_RADIO && !strcmp(radio.url, now.url);
    if (active) {
      if (radio.skipTo < 0) lastPos = radio.posS;
      if (!savedOn || millis() - savedAt > 30000) saveState(true, lastPos);
    } else if (savedOn && !(radio.music && radio.playing && radio.source == SRC_RADIO && !radio.paused)) {
      resumePos = lastPos;
      saveState(false, lastPos);
    }
  }

  /** The folder that played last, from NVS: its track at its second, or (alarm) the folder from its start. */
  void doResume(bool fromStart) {
    Preferences p;
    p.begin("music", true);
    String id = p.getString("rId", ""), u = p.getString("rUrl", ""), title = p.getString("rTtl", "");
    int st = p.getInt("rSt", 0);
    uint32_t pos = p.getUInt("rPos", 0);
    p.end();
    if (!id.length()) return;
    for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) delay(500);   // at the start Wi-Fi comes later
    if (fromStart) st = 0;
    MEntry *tmp = (MEntry *)heap_caps_malloc(sizeof(MEntry) * MusicPage, MALLOC_CAP_SPIRAM);
    if (!tmp) return;
    int tot = 0, n = -1;
    for (int tries = 0; tries < 3 && n < 0; tries++) {   // the NAS may still wake up
      n = browseInto(id.c_str(), st, tmp, MusicPage, tot);
      if (n < 0) delay(3000);
    }
    if (n <= 0) { free(tmp); Serial.printf("[music] resume: %s not there (%s)\n", id.c_str(), error); return; }
    qCount = 0;
    int first = -1;
    for (int k = 0; k < n; k++) {
      if (tmp[k].folder) continue;
      if (!fromStart && u == tmp[k].url) first = qCount;
      q[qCount++] = tmp[k];
    }
    free(tmp);
    if (!qCount) return;
    snprintf(qId, sizeof qId, "%s", id.c_str());
    snprintf(qTitle, sizeof qTitle, "%s", title.c_str());
    qStart = st;
    qTotal = tot;
    failures = 0;
    if (!fromStart && first < 0) pos = 0;   // the track is gone: the folder from its start
    qPos = makeOrder(fromStart ? -1 : first);
    Serial.printf("[music] resume %s track %d at %lu s\n", qTitle, first, (unsigned long)(fromStart ? 0 : pos));
    startTrack(fromStart ? 0 : pos);
  }

  /** Called by the radio task when a track has ended (or did not start). */
  static void onTrackEnd();
};
static Music music;

void Music::onTrackEnd() { music.send(M_ENDED); }
