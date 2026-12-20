// Tidal, an experiment: the subscriber's own tracks, albums and playlists, played straight from Tidal.
//
//   Unofficial. Tidal's developer terms keep full tracks to its own players; this uses the web interface its apps
//   use, as python-tidal does. It may stop working any day. Off until the user enters a client ID on the web page:
//   none is in this source, and none belongs in the repository.
//   Login: OAuth device flow (RFC 8628). The board shows a link with a code, the user logs in at Tidal's own page;
//   the password never comes here. The refresh token is kept in NVS ("tidal"/"ref") and never leaves the board
//   except to Tidal. These requests check the server's certificate (the core's CA bundle), unlike the public feeds.
//   Folders: "#tdl" and below, beside the media server's and the podcasts' (Music::browseInto). A track's URL is
//   "tidal:<id>", so the queue, the resume and the list know it again; resolve() asks for the real address just
//   before it plays (it expires). Streams with copy protection are left alone: the track does not play.
//   Everything here runs in the music task; the menu and the web page read the state.
#pragma once
#include "mbedtls/base64.h"

extern const uint8_t tidalCaStart[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t tidalCaEnd[] asm("_binary_x509_crt_bundle_end");

/** ArduinoJson's memory from PSRAM: a page of 40 tracks is too much for the internal RAM. */
struct PsAllocator : ArduinoJson::Allocator {
  void *allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
  void deallocate(void *p) override { heap_caps_free(p); }
  void *reallocate(void *p, size_t n) override { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }
};
static PsAllocator psAlloc;

struct Tidal {
  enum State : uint8_t { T_OFF, T_READY, T_WAIT, T_LINKED };   // no client ID / not logged in / code shown / logged in
  volatile uint8_t state = T_OFF;
  volatile bool busy = false;
  bool lossless = true;               // ask for FLAC 16/44.1; else AAC 320
  char error[64] = "";
  char userCode[16] = "", link[80] = "";
  char lastFormat[40] = "";           // what the last track came as: "LOSSLESS flac"
  char net[96] = "";                  // the last connection that failed: why, and the memory then
  uint16_t netFails = 0, netAsked = 0;

  // Typed on the web page, taken over by the music task.
  char newId[80] = "", newSecret[100] = "";

  String clientId, clientSecret, refresh, access, deviceCode, userId, country;
  uint32_t accessUntil = 0;           // millis(); 0 = none
  uint32_t codeUntil = 0, nextPoll = 0, pollMs = 5000;
  uint32_t backoffAt = 0, backoffMs = 0;

  bool linked() const { return state == T_LINKED; }
  static bool isTrack(const char *u) { return !strncmp(u, "tidal:", 6); }
  static bool isFolder(const char *id) { return !strncmp(id, "#tdl", 4); }
  int codeLeft() const { return state == T_WAIT ? max<int32_t>(0, (int32_t)(codeUntil - millis()) / 1000) : 0; }

  void begin() {
    Preferences p;
    p.begin("tidal", true);
    clientId = p.getString("cid", "");
    clientSecret = p.getString("csec", "");
    refresh = p.getString("ref", "");
    userId = p.getString("uid", "");
    country = p.getString("cc", "");
    lossless = p.getBool("flac", true);
    p.end();
    state = !clientId.length() ? T_OFF : refresh.length() && userId.length() ? T_LINKED : T_READY;
  }
  void setLossless(bool on) {
    lossless = on;
    Preferences p;
    p.begin("tidal", false);
    p.putBool("flac", on);
    p.end();
  }

  // ---- in the music task ----

  /** A client ID and its secret from the web page (both empty: everything is forgotten). */
  void takeCredentials() {
    logout();
    clientId = newId;
    clientSecret = newSecret;
    memset(newSecret, 0, sizeof newSecret);
    clientId.trim();
    clientSecret.trim();
    Preferences p;
    p.begin("tidal", false);
    p.putString("cid", clientId);
    p.putString("csec", clientSecret);
    p.end();
    error[0] = 0;
    state = clientId.length() ? T_READY : T_OFF;
  }
  void logout() {
    refresh = access = deviceCode = userId = "";
    accessUntil = 0;
    userCode[0] = link[0] = error[0] = 0;
    Preferences p;
    p.begin("tidal", false);
    p.remove("ref");
    p.remove("uid");
    p.end();
    state = clientId.length() ? T_READY : T_OFF;
  }
  /** Logged out because of the error, which stays to be read. */
  void logoutFor(const char *format) {
    char keep[64];
    snprintf(keep, sizeof keep, format, error);
    logout();
    snprintf(error, sizeof error, "%s", keep);
  }

  /** Asks Tidal for a code; the page shows it, poll() waits for the user's login. */
  void login() {
    if (state == T_OFF) { snprintf(error, sizeof error, "no client ID"); return; }
    logout();
    JsonDocument doc(&psAlloc);
    int code = post("https://auth.tidal.com/v1/oauth2/device_authorization",
                    "client_id=" + enc(clientId) + "&scope=r_usr%20w_usr%20w_sub", doc);
    if (code != 200) { fail("login", code, doc); return; }
    deviceCode = doc["deviceCode"] | "";
    snprintf(userCode, sizeof userCode, "%s", doc["userCode"] | "");
    String l = doc["verificationUriComplete"] | "";
    if (!l.length()) l = doc["verificationUri"] | "";
    if (l.length() && !l.startsWith("http")) l = "https://" + l;
    if (!deviceCode.length() || !l.startsWith("https://link.tidal.com")) { snprintf(error, sizeof error, "login: odd answer"); return; }
    snprintf(link, sizeof link, "%s", l.c_str());
    codeUntil = millis() + (doc["expiresIn"] | 300) * 1000UL;
    pollMs = max(2, doc["interval"] | 5) * 1000UL;
    nextPoll = millis() + pollMs;
    state = T_WAIT;
  }

  /** Every second: is the login done? */
  void poll() {
    if (state != T_WAIT || (int32_t)(millis() - nextPoll) < 0) return;
    if ((int32_t)(millis() - codeUntil) >= 0) { logout(); snprintf(error, sizeof error, "the code has expired"); return; }
    JsonDocument doc(&psAlloc);
    int code = post("https://auth.tidal.com/v1/oauth2/token",
                    "client_id=" + enc(clientId) + secretArg() + "&device_code=" + enc(deviceCode) +
                    "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&scope=r_usr%20w_usr%20w_sub", doc);
    nextPoll = millis() + pollMs;
    if (code == 200) {
      if (!takeTokens(doc)) { snprintf(error, sizeof error, "login: no token in the answer"); logoutFor("%s"); return; }
      if (!whoAmI()) { logoutFor("%s"); return; }
      userCode[0] = link[0] = error[0] = 0;
      deviceCode = "";
      state = T_LINKED;
      Serial.println("[tidal] logged in");
      toast("Tidal connected");
      return;
    }
    if (code < 0) return;                                   // Wi-Fi: asked again
    const char *e = doc["error"] | "";
    if (!strcmp(e, "authorization_pending")) return;
    if (!strcmp(e, "slow_down")) { pollMs += 5000; return; }
    fail("login", code, doc);
    logoutFor("%s");
  }

  /** Tokens from an answer. Tidal may hand out a new refresh token; the old one is dead then. */
  bool takeTokens(JsonDocument &doc) {
    String a = doc["access_token"] | "";
    if (!a.length()) return false;
    access = a;
    long s = constrain(doc["expires_in"] | 3600L, 120L, 864000L);
    accessUntil = millis() + (uint32_t)(s - 60) * 1000u;
    if (!accessUntil) accessUntil = 1;
    String r = doc["refresh_token"] | "";
    if (r.length() && r != refresh) {
      refresh = r;
      Preferences p;
      p.begin("tidal", false);
      p.putString("ref", refresh);
      p.end();
    }
    return true;
  }

  bool renew() {
    if (!refresh.length()) { snprintf(error, sizeof error, "not logged in"); return false; }
    JsonDocument doc(&psAlloc);
    int code = post("https://auth.tidal.com/v1/oauth2/token",
                    "client_id=" + enc(clientId) + secretArg() + "&grant_type=refresh_token&refresh_token=" + enc(refresh), doc);
    if (code == 200 && takeTokens(doc)) return true;
    fail("token", code, doc);
    if (code == 400 || code == 401) logoutFor("log in again (%.40s)");   // refused, not a network fault
    return false;
  }

  bool whoAmI() {
    JsonDocument doc(&psAlloc);
    if (get("sessions", doc, nullptr) != 200) return false;
    userId = doc["userId"].as<String>();
    country = doc["countryCode"] | "";
    if (!userId.length() || userId == "null") { snprintf(error, sizeof error, "login: no user"); return false; }
    Preferences p;
    p.begin("tidal", false);
    p.putString("uid", userId);
    p.putString("cc", country);
    p.end();
    return true;
  }

  // ---- folders ----

  /** One page of a folder into out; -1 on failure (error says why). */
  int browse(const char *id, int from, MEntry *out, int max, int &totalOut) {
    error[0] = 0;
    if (!linked()) { snprintf(error, sizeof error, "Tidal: not logged in"); return -1; }
    if (!strcmp(id, "#tdl")) {
      static const char *const Top[][2] = {{"#tdl:fav", "My tracks"}, {"#tdl:alb", "My albums"},
                                            {"#tdl:pls", "My playlists"}, {"#tdl:art", "My artists"}};
      int n = 0;
      for (auto &t : Top) {
        MEntry &e = out[n++];
        memset(&e, 0, sizeof e);
        e.folder = true;
        snprintf(e.id, sizeof e.id, "%s", t[0]);
        snprintf(e.title, sizeof e.title, "%s", t[1]);
      }
      totalOut = n;
      return n;
    }
    const char *a = strlen(id) > 5 ? id + 5 : "";           // after "#tdl:"
    String path;
    char kind = 't';                                        // the folder holds tracks, albums, playlists or artists
    int heads = 0;                                          // entries of our own before Tidal's
    String me = "users/" + userId;
    const char *Newest = "&order=DATE&orderDirection=DESC";
    if (!strcmp(a, "fav")) path = me + "/favorites/tracks?x=1" + Newest;
    else if (!strcmp(a, "alb")) { path = me + "/favorites/albums?x=1" + Newest; kind = 'a'; }
    else if (!strcmp(a, "pls")) { path = me + "/playlistsAndFavoritePlaylists?x=1" + Newest; kind = 'p'; }
    else if (!strcmp(a, "art")) { path = me + "/favorites/artists?x=1" + Newest; kind = 'r'; }
    else if (a[0] == '?') {                                 // "?r:words": artists; a: albums; t: tracks
      kind = a[1] && a[2] == ':' ? a[1] : 't';
      path = String("search/") + (kind == 'r' ? "artists" : kind == 'a' ? "albums" : "tracks") + "?query=" + enc(a[1] && a[2] == ':' ? a + 3 : a + 1);
    }
    else if (!strncmp(a, "a:", 2)) path = "albums/" + enc(a + 2) + "/tracks?x=1";
    else if (!strncmp(a, "p:", 2)) path = "playlists/" + enc(a + 2) + "/tracks?x=1";
    // An artist: the albums, and before them two folders with the best known tracks and the short records.
    else if (!strncmp(a, "r:", 2)) { path = "artists/" + enc(a + 2) + "/albums?x=1"; kind = 'a'; heads = 2; }
    else if (!strncmp(a, "s:", 2)) { path = "artists/" + enc(a + 2) + "/albums?filter=EPSANDSINGLES"; kind = 'a'; }
    else if (!strncmp(a, "h:", 2)) path = "artists/" + enc(a + 2) + "/toptracks?x=1";
    else { snprintf(error, sizeof error, "no such folder"); return -1; }
    int own = max_(heads - from, 0);
    path += "&limit=" + String(max - own) + "&offset=" + String(max_(from - heads, 0));

    JsonDocument filter;
    filter["totalNumberOfItems"] = true;
    JsonObject f = filter["items"].add<JsonObject>();
    fields(f);
    fields(f["item"].to<JsonObject>());
    fields(f["playlist"].to<JsonObject>());
    JsonDocument doc(&psAlloc);
    int code = get(path, doc, &filter);
    if (code == 404) snprintf(error, sizeof error, "No longer on Tidal");   // a favourite can outlive its album
    if (code != 200) return -1;
    totalOut = (doc["totalNumberOfItems"] | 0) + heads;
    int n = 0;
    for (int h = from; h < heads; h++) {
      MEntry &e = out[n++];
      memset(&e, 0, sizeof e);
      e.folder = true;
      snprintf(e.id, sizeof e.id, "#tdl:%c:%s", h ? 's' : 'h', a + 2);
      snprintf(e.title, sizeof e.title, "%s", h ? "EPs and singles" : "Top tracks");
    }
    for (JsonObject w : doc["items"].as<JsonArray>()) {
      if (n >= max) break;
      JsonObject it = w;
      if (w["item"].is<JsonObject>()) it = w["item"].as<JsonObject>();
      else if (w["playlist"].is<JsonObject>()) it = w["playlist"].as<JsonObject>();
      String key = kind == 'p' ? it["uuid"].as<String>() : it["id"].as<String>();
      if (!key.length() || key == "null" || key.length() > 60) continue;
      MEntry &e = out[n++];
      memset(&e, 0, sizeof e);
      const char *title = it["title"] | (it["name"] | "?");
      JsonArray artists = it["artists"].as<JsonArray>();
      String who = artists[0]["name"] | (it["artist"]["name"] | "");
      if (kind == 't') {
        for (size_t k = 1; k < artists.size() && k < 3; k++) { who += ", "; who += artists[k]["name"] | ""; }
        const char *ver = it["version"] | "";
        if (ver[0] && !strstr(title, ver)) snprintf(e.title, sizeof e.title, "%s (%s)", title, ver);
        else snprintf(e.title, sizeof e.title, "%s", title);
        snprintf(e.id, sizeof e.id, "#tdt:%s", key.c_str());
        snprintf(e.url, sizeof e.url, "tidal:%s", key.c_str());
        snprintf(e.artist, sizeof e.artist, "%s", who.c_str());
        snprintf(e.album, sizeof e.album, "%s", it["album"]["title"] | "");
        String c = it["album"]["cover"] | "";
        c.replace("-", "/");
        if (c.length()) snprintf(e.art, sizeof e.art, "https://resources.tidal.com/images/%s/160x160.jpg", c.c_str());
        e.durS = it["duration"] | 0;
      } else {
        e.folder = true;
        snprintf(e.id, sizeof e.id, "#tdl:%c:%s", kind, key.c_str());
        e.kind = kind;
        snprintf(e.title, sizeof e.title, "%s", title);
        if (kind == 'a') {
          snprintf(e.artist, sizeof e.artist, "%s", who.c_str());
          snprintf(e.album, sizeof e.album, "%.4s", it["releaseDate"] | "");      // a folder has the year here
        }
        String c = it[kind == 'a' ? "cover" : kind == 'r' ? "picture" : "squareImage"] | "";
        c.replace("-", "/");
        if (c.length()) snprintf(e.art, sizeof e.art, "https://resources.tidal.com/images/%s/160x160.jpg", c.c_str());
      }
    }
    return n;
  }
  static int max_(int x, int y) { return x > y ? x : y; }
  static void fields(JsonObject f) {
    for (const char *k : {"id", "uuid", "title", "name", "version", "duration", "cover", "picture", "squareImage", "releaseDate"}) f[k] = true;
    f["artist"]["name"] = true;
    f["artists"][0]["name"] = true;
    f["album"]["title"] = true;
    f["album"]["cover"] = true;
  }

  // ---- a track's address ----

  bool resolve(const char *url, String &out) {
    error[0] = 0;
    if (!linked()) { snprintf(error, sizeof error, "Tidal: not logged in"); return false; }
    int r = lossless ? playback(url + 6, "LOSSLESS", out) : 0;
    if (r == 0) r = playback(url + 6, "HIGH", out);         // also when FLAC came in pieces (DASH)
    return r > 0;
  }

  /** 1 = out is the address, 0 = not in this quality (or not as one file), -1 = not at all. */
  int playback(const char *id, const char *quality, String &out) {
    JsonDocument filter, doc(&psAlloc);
    for (const char *k : {"assetPresentation", "audioQuality", "manifestMimeType", "manifest"}) filter[k] = true;
    int code = get("tracks/" + enc(id) + "/playbackinfopostpaywall?audioquality=" + quality +
                   "&playbackmode=STREAM&assetpresentation=FULL&immersiveaudio=false", doc, &filter);
    if (code != 200) return -1;
    if (!strcmp(doc["assetPresentation"] | "", "PREVIEW")) { snprintf(error, sizeof error, "Tidal gives a preview only"); return -1; }
    if (!strstr(doc["manifestMimeType"] | "", "vnd.tidal.bts")) { snprintf(error, sizeof error, "Tidal: stream in pieces (DASH)"); return 0; }
    const char *b64 = doc["manifest"] | "";
    size_t n = strlen(b64), len = 0;
    char *m = (char *)heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM);
    if (!m) { snprintf(error, sizeof error, "no memory"); return -1; }
    if (mbedtls_base64_decode((uint8_t *)m, n, &len, (const uint8_t *)b64, n)) len = 0;
    JsonDocument man(&psAlloc);
    DeserializationError e = deserializeJson(man, (const char *)m, len);
    free(m);
    if (e) { snprintf(error, sizeof error, "Tidal: manifest not readable"); return -1; }
    if (strcmp(man["encryptionType"] | "NONE", "NONE")) { snprintf(error, sizeof error, "Tidal: copy-protected"); return 0; }
    out = man["urls"][0] | "";
    if (!out.startsWith("https://") || out.length() >= Radio::DirectLen) { snprintf(error, sizeof error, "Tidal: no usable address"); return -1; }
    snprintf(lastFormat, sizeof lastFormat, "%s %s", doc["audioQuality"] | "?", man["codecs"] | "?");
    Serial.printf("[tidal] track %s: %s\n", id, lastFormat);   // never the address: it is signed
    error[0] = 0;
    return 1;
  }

  // ---- HTTPS ----

  static String enc(const String &s) { return Radio::urlEncode(s); }
  String secretArg() { return clientSecret.length() ? "&client_secret=" + enc(clientSecret) : String(); }

  void fail(const char *what, int code, JsonDocument &doc) {
    const char *m = doc["error_description"] | (doc["userMessage"] | (doc["error"] | ""));
    if (code < 0) { if (!error[0]) snprintf(error, sizeof error, "Tidal not reachable"); }
    else if (m[0]) snprintf(error, sizeof error, "%.48s (%d)", m, code);
    else snprintf(error, sizeof error, "Tidal %s: HTTP %d", what, code);
    Serial.printf("[tidal] %s: %d %s\n", what, code, error);
  }

  int post(const char *url, const String &form, JsonDocument &doc) { return request(url, &form, doc, nullptr); }

  /** GET on the API, with a fresh access token; once more with a new one after a 401. */
  int get(const String &path, JsonDocument &doc, JsonDocument *filter) {
    int code = -1;
    for (int round = 0; round < 2; round++) {
      if ((!accessUntil || (int32_t)(millis() - accessUntil) >= 0) && !renew()) return -1;
      String u = "https://api.tidal.com/v1/" + path;
      if (country.length()) { u += path.indexOf('?') < 0 ? "?countryCode=" : "&countryCode="; u += country; }
      code = request(u.c_str(), nullptr, doc, filter);
      if (code != 401) break;
      accessUntil = 0;
    }
    if (code != 200) fail("request", code, doc);
    return code;
  }

  /** Once more when no connection came about (nothing was sent then, or a GET). */
  int request(const char *url, const String *form, JsonDocument &doc, JsonDocument *filter) {
    int code = -1;
    // About one TLS connection in six is reset while it is set up (seen here 2026-12-20, not from a PC).
    for (int i = 0; i < 6; i++) {
      if (i) delay(150 * i);
      code = requestOnce(url, form, doc, filter);
      if (code != -1 || WiFi.status() != WL_CONNECTED) break;
    }
    return code;
  }

  /** The status code (-1: no answer, -2: not asked or lost on the way), the JSON in doc (an error's whole, for its message). */
  int requestOnce(const char *url, const String *form, JsonDocument &doc, JsonDocument *filter) {
    doc.clear();
    // Told to slow down: no request at all for a while. Going on could cost the account.
    if (backoffMs && millis() - backoffAt < backoffMs) {
      snprintf(error, sizeof error, "Tidal wants a pause: %lu min", (unsigned long)((backoffMs - (millis() - backoffAt)) / 60000 + 1));
      return -2;
    }
    backoffMs = 0;
    if (WiFi.status() != WL_CONNECTED) return -1;
    // While a track plays some 21 KB are free, for moments less: wait for a better one.
    for (uint32_t w0 = millis(); heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 20000 && millis() - w0 < 3000;) vTaskDelay(pdMS_TO_TICKS(20));
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 20000) { snprintf(error, sizeof error, "too little memory for HTTPS"); return -2; }
    error[0] = 0;
    netAsked++;
    uint32_t t0 = millis(), h0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), b0 = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    WiFiClientSecure tls;
    tls.setCACertBundle(tidalCaStart, tidalCaEnd - tidalCaStart);
    HTTPClient http;
    http.setTimeout(8000);
    http.setConnectTimeout(5000);
    http.useHTTP10(true);
    http.setUserAgent("phosphor/" FW_VERSION);
    if (!http.begin(tls, url)) return -1;
    static const char *Keys[] = {"Retry-After"};
    http.collectHeaders(Keys, 1);
    int code;
    if (form) {
      http.addHeader("Content-Type", "application/x-www-form-urlencoded");
      code = http.POST((uint8_t *)form->c_str(), form->length());
    } else {
      http.addHeader("Authorization", "Bearer " + access);
      code = http.GET();
    }
    if (code <= 0) {
      char why[40] = "";
      int e = tls.lastError(why, sizeof why);
      netFails++;
      snprintf(net, sizeof net, "%d, tls -0x%04X %.30s, %lu ms, heap %lu/%lu", code, -e, why, (unsigned long)(millis() - t0),
               (unsigned long)h0, (unsigned long)b0);
      http.end();
      // A form that may have arrived is not sent twice: a refresh token counts once.
      return form && code != HTTPC_ERROR_CONNECTION_REFUSED ? -2 : -1;
    }
    size_t len = 0;
    char *b = body(http, len);
    String retry = http.header("Retry-After");
    http.end();
    if (!b) { snprintf(error, sizeof error, "no memory"); return -2; }
    if (code == 429 || (code == 403 && strcasestr(b, "abuse"))) {
      uint32_t s = retry.toInt();
      if (!s) s = code == 429 ? 120 : 3600;
      backoffMs = constrain(s, (uint32_t)30, (uint32_t)86400) * 1000u;
      backoffAt = millis();
    }
    DeserializationError e = filter && code == 200
      ? deserializeJson(doc, (const char *)b, len, DeserializationOption::Filter(*filter))
      : deserializeJson(doc, (const char *)b, len);
    free(b);
    if (e && code == 200) { snprintf(error, sizeof error, "Tidal: answer not readable"); return -2; }
    return code;
  }

  static char *body(HTTPClient &http, size_t &len) {
    static const size_t Max = 512 * 1024;
    size_t cap = 32 * 1024;
    char *buf = (char *)heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM);
    WiFiClient *s = http.getStreamPtr();
    int size = http.getSize();
    uint32_t last = millis();
    len = 0;
    while (buf && s && (size < 0 || len < (size_t)size) && (s->connected() || s->available()) && millis() - last < 8000 && len < Max) {
      int a = s->available();
      if (a <= 0) { delay(5); continue; }
      if (len + a > cap && cap < Max) {
        char *nb = (char *)heap_caps_realloc(buf, min(Max, cap * 2) + 1, MALLOC_CAP_SPIRAM);
        if (!nb) break;
        buf = nb;
        cap = min(Max, cap * 2);
      }
      int r = s->read((uint8_t *)buf + len, min<size_t>(a, cap - len));
      if (r > 0) { len += r; last = millis(); }
    }
    if (buf) buf[len] = 0;
    return buf;
  }
};
static Tidal tidal;
