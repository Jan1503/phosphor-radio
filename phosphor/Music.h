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
//   A task of its own (CPU 0) does the network work; the menu and the web page only send it commands.
#pragma once

static const int MusicPage = 40;
static const int MusicIdLen = 96, MusicTitleLen = 80, MusicTagLen = 48;

struct MEntry {
  char id[MusicIdLen];
  char title[MusicTitleLen];
  char artist[MusicTagLen];
  char album[MusicTagLen];
  char url[StUrlLen];        // tracks: the file
  char art[StUrlLen];        // the album art, if the server has one
  uint32_t durS;
  bool folder;
};

struct MServer {
  char name[48];
  char ctl[160];
};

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
  int restoreSel = -1;              // after going up: where the cursor was

  // The queue.
  MEntry *q = nullptr;              // PSRAM, MusicPage entries
  int qCount = 0, qPos = -1;
  uint8_t order[MusicPage];
  char qId[MusicIdLen] = "";
  int qStart = 0, qTotal = 0;
  bool shuffle = false;
  int failures = 0;                 // tracks in a row that would not play: stop after 3
  MEntry now;                       // what plays
  volatile bool hasNow = false;

  QueueHandle_t cmds = nullptr;
  enum Op : uint8_t { M_SEARCH, M_BROWSE, M_NEXT, M_PREV, M_PLAY, M_ENDED, M_ADDRESS, M_AGAIN };
  struct Cmd { uint8_t op; int a, b; char s[MusicIdLen]; };
  SemaphoreHandle_t lock = nullptr;

  bool ready() const { return ctl[0] != 0; }

  void begin() {
    if (!psramFound()) return;
    list = (MEntry *)heap_caps_calloc(MusicPage, sizeof(MEntry), MALLOC_CAP_SPIRAM);
    q = (MEntry *)heap_caps_calloc(MusicPage, sizeof(MEntry), MALLOC_CAP_SPIRAM);
    found = (MServer *)heap_caps_calloc(8, sizeof(MServer), MALLOC_CAP_SPIRAM);
    lock = xSemaphoreCreateMutex();
    cmds = xQueueCreate(6, sizeof(Cmd));
    if (!list || !q || !found || !lock || !cmds) return;
    Preferences p;
    p.begin("music", true);
    snprintf(ctl, sizeof ctl, "%s", p.getString("ctl", "").c_str());
    snprintf(serverName, sizeof serverName, "%s", p.getString("name", "").c_str());
    shuffle = p.getBool("shuf", false);
    p.end();
    xTaskCreatePinnedToCore([](void *self) { ((Music *)self)->run(); }, "music", 8192, this, 1, nullptr, 0);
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
    depth = 0;
    snprintf(listTitle, sizeof listTitle, "%s", serverName[0] ? serverName : "Music");
    browse("0", 0);
  }
  /** Opens folder i of the list shown. */
  void open(int i, int menuSel) {
    if (i < 0 || i >= count || !list[i].folder || loading) return;
    if (depth < MaxDepth) {
      Crumb &c = path[depth++];
      snprintf(c.id, sizeof c.id, "%s", listId);
      snprintf(c.title, sizeof c.title, "%s", listTitle);
      c.start = start;
      c.sel = menuSel;
    }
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
  void browse(const char *id, int from) {
    loading = true;
    send(M_BROWSE, from, 0, id);
  }
  /** Plays track i of the list shown, and the folder's tracks after it (shuffled: all of them, i first). */
  void play(int i) { send(M_PLAY, i, 0); }
  /** All tracks of the folder shown, from the first (or shuffled). */
  void playAll(bool shuffled) { send(M_PLAY, -1, shuffled ? 1 : 0); }
  void next() { send(M_NEXT); }
  /** The track that played, once more (after a stop). */
  void again() { send(M_AGAIN); }
  /** Forgets the server (the menu then searches again). */
  void forget() {
    ctl[0] = 0; serverName[0] = 0; count = 0; depth = 0; foundCount = 0;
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
      if (xQueueReceive(cmds, &c, portMAX_DELAY) != pdTRUE) continue;
      switch (c.op) {
        case M_SEARCH: doSearch(); searching = false; break;
        case M_ADDRESS: doAddress(c.s); searching = false; break;
        case M_BROWSE: doBrowse(c.s, c.a); loading = false; break;
        case M_PLAY: doPlay(c.a, c.b != 0); break;
        case M_NEXT: step(1, false); break;
        case M_PREV: step(-1, false); break;
        case M_ENDED: step(1, true); break;
        case M_AGAIN: if (hasNow) startTrack(); break;
      }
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

  /** GET (body null) or SOAP POST; the answer whole, in PSRAM, 0-terminated; the caller frees it. */
  char *fetch(const char *url, const char *body, size_t &len) {
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(8000);
    http.setConnectTimeout(4000);
    http.useHTTP10(true);
    http.setUserAgent("phosphor/" FW_VERSION " UPnP/1.0");
    if (!http.begin(client, url)) { snprintf(error, sizeof error, "bad address"); return nullptr; }
    int code;
    if (body) {
      http.addHeader("Content-Type", "text/xml; charset=\"utf-8\"");
      http.addHeader("SOAPAction", "\"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"");
      code = http.POST((uint8_t *)body, strlen(body));
    } else {
      code = http.GET();
    }
    if (code != 200) {
      snprintf(error, sizeof error, code < 0 ? "server not reachable" : "server says %d", code);
      http.end();
      return nullptr;
    }
    const size_t Max = 512 * 1024;
    size_t cap = 64 * 1024;
    char *buf = (char *)heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM);
    len = 0;
    WiFiClient *s = http.getStreamPtr();
    uint32_t last = millis();
    while (buf && (http.connected() || s->available()) && millis() - last < 8000) {
      int a = s->available();
      if (a <= 0) { delay(5); continue; }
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
    String n = String(" ") + name + "=\"";
    const char *a = strstr(p, n.c_str());
    if (!a || (gt && a > gt)) return "";
    a += n.length();
    const char *e = strchr(a, '"');
    return e ? unescape(String(a).substring(0, e - a)) : "";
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
  /** "H:MM:SS.mmm" -> seconds. */
  static uint32_t hms(const String &d) {
    int h = 0, m = 0, s = 0;
    if (sscanf(d.c_str(), "%d:%d:%d", &h, &m, &s) == 3) return h * 3600 + m * 60 + s;
    return 0;
  }

  /** Browse: one page of a folder into out (at most max entries); -1 on failure, else the count. */
  int browseInto(const char *id, int from, MEntry *out, int max, int &totalOut) {
    if (!ready()) { snprintf(error, sizeof error, "no server chosen"); return -1; }
    char body[900];
    snprintf(body, sizeof body,
             "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:Browse "
             "xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><ObjectID>%s</ObjectID>"
             "<BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter><StartingIndex>%d</StartingIndex>"
             "<RequestedCount>%d</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>",
             xmlEscape(id).c_str(), from, max);
    size_t len = 0;
    char *x = fetch(ctl, body, len);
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
      if (!folder) {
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
              if (u.length() < StUrlLen) {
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
      if (e.id[0]) n++;
      p = end;
    }
    return n;
  }

  void doBrowse(const char *id, int from) {
    error[0] = 0;
    MEntry *tmp = (MEntry *)heap_caps_malloc(sizeof(MEntry) * MusicPage, MALLOC_CAP_SPIRAM);
    if (!tmp) { snprintf(error, sizeof error, "no memory"); return; }
    int tot = 0;
    int n = browseInto(id, from, tmp, MusicPage, tot);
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

  void startTrack() {
    if (qPos < 0 || qPos >= qCount) return;
    now = q[order[qPos]];
    hasNow = true;
    char t[128];
    if (now.artist[0]) snprintf(t, sizeof t, "%s - %s", now.artist, now.title);
    else snprintf(t, sizeof t, "%s", now.title);
    radio.playTrack(now.album[0] ? now.album : listTitle, now.url, t, now.durS);
    songs.add(t, "Music");
    // The album art as the cover (the decoder in Pictures; a missing one leaves the note symbol).
    pictures.clearCover();
#if HAS_RADIO
    if (now.art[0]) {
      size_t len = 0;
      uint8_t *data = pictures.download(String(now.art), len);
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

  /** Called by the radio task when a track has ended (or did not start). */
  static void onTrackEnd();
};
static Music music;

void Music::onTrackEnd() { music.send(M_ENDED); }
