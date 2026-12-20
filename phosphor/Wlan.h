// The Wi-Fi networks Phosphor knows, and networks with a sign-in page (captive portal).
//
//   Several networks: the first one of the list that is there is taken, at the start and after 20 s without a
//   connection. The one connected to last by hand stands first. Kept in NVS ("wifi"), passwords included.
//
//   Sign-in page: hotels, companies and guest networks answer every web request with a page of their own until
//   somebody accepts it, and then let that device (its MAC address) through. Phosphor has no browser, so it lends
//   its connection to a phone: it opens its own access point with a password from the display and passes the
//   phone's traffic on under its own address (NAT). The phone shows the network's page as it would in that network;
//   accepted there, it counts for Phosphor. As soon as the internet answers, the access point closes.
//   Whether a page is in the way: http://connectivitycheck.gstatic.com/generate_204, as Android does, answers with
//   the code 204 and nothing else. Asked after each connection; again and again only where a page was seen.
#pragma once
#include "esp_netif.h"
#include "dhcpserver/dhcpserver.h"

extern bool g_apMode;                      // the set-up access point is on (Net.h)
extern char g_apName[];

// "New, by phone" in the menu: the next start opens the set-up access point. Outlives a restart, not a power cut.
RTC_NOINIT_ATTR static uint32_t g_setupOnce;
static const uint32_t SetupMagic = 0x53455455;

struct KnownNet { char ssid[33]; char pass[65]; uint8_t portal; };   // portal: it once had a sign-in page

struct Wlan {
  static const int Max = 8;
  KnownNet nets[Max];
  int count = 0;

  // ---- the list ----

  void load() {
    Preferences p;
    p.begin("wifi", true);
    count = min<int>(p.getUChar("n", 0), Max);
    if (count && p.getBytes("nets", nets, sizeof(KnownNet) * count) != sizeof(KnownNet) * count) count = 0;
    p.end();
    for (int i = 0; i < count; i++) nets[i].ssid[32] = nets[i].pass[64] = 0;
    if (!count && cfg.ssid.length()) add(cfg.ssid.c_str(), cfg.pass.c_str());   // the one network before 0.15
  }
  void save() {
    Preferences p;
    p.begin("wifi", false);
    p.putBytes("nets", nets, sizeof(KnownNet) * max(count, 1));
    p.putUChar("n", count);
    p.end();
  }
  int find(const char *ssid) const {
    for (int i = 0; i < count; i++) if (!strcmp(nets[i].ssid, ssid)) return i;
    return -1;
  }
  /** New, or known with another password; first = before the others. A full list loses its last one. */
  void add(const char *ssid, const char *pass, bool first = true) {
    if (!ssid[0] || strlen(ssid) > 32 || strlen(pass) > 64) return;
    KnownNet k = {};
    snprintf(k.ssid, sizeof k.ssid, "%s", ssid);
    snprintf(k.pass, sizeof k.pass, "%s", pass);
    int i = find(ssid);
    if (i >= 0) k.portal = nets[i].portal;
    if (i >= 0 && !first) { nets[i] = k; save(); return; }
    if (i < 0) { if (count < Max) count++; i = count - 1; }
    int at = first ? 0 : i;
    memmove(&nets[at + 1], &nets[at], sizeof(KnownNet) * (i - at));
    nets[at] = k;
    save();
  }
  void remove(int i) {
    if (i < 0 || i >= count || count < 2) return;          // the last one stays: without any the board is set up anew
    memmove(&nets[i], &nets[i + 1], sizeof(KnownNet) * (count - i - 1));
    count--;
    save();
  }
  void toFront(int i) {
    if (i <= 0 || i >= count) return;
    KnownNet k = nets[i];
    memmove(&nets[1], &nets[0], sizeof(KnownNet) * i);
    nets[0] = k;
    save();
  }

  // ---- finding one that is there (from Net::loop) ----

  enum Phase : uint8_t { P_IDLE, P_SCAN, P_JOIN, P_PAUSE };
  Phase phase = P_IDLE;
  uint32_t since = 0, lostAt = 0;
  uint8_t tried = 0;                       // bit per network, until one works
  bool setup = false;                      // set-up asked for by hand: the known networks have to wait

  static void join(const char *ssid, const char *pass) {
    Serial.printf("[net] connecting to %s\n", ssid);
    WiFi.begin(ssid, pass[0] ? pass : nullptr);
  }
  void startScan(uint32_t now) {
    WiFi.disconnect(false, false);         // a scan does not start while the board tries to connect
    WiFi.scanDelete();
    WiFi.scanNetworks(true, false, false, 120);
    phase = P_SCAN;
    since = now;
  }
  /** Only with more than one network: a single one is left to the core, which keeps trying. */
  void seek(uint32_t now, bool ever) {
    if (WiFi.status() == WL_CONNECTED) { phase = P_IDLE; lostAt = 0; tried = 0; return; }
    if (count < 2 || setup) return;
    if (g_apMode && WiFi.softAPgetStationNum() > 0) { phase = P_IDLE; return; }   // somebody is setting it up: hold still
    switch (phase) {
      case P_IDLE:
        if (!lostAt) lostAt = now | 1;
        if (!ever || now - lostAt > 20000) startScan(now);
        break;
      case P_SCAN: {
        int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_RUNNING && now - since < 15000) return;
        int pick = -1;
        for (int i = 0; i < count && pick < 0; i++) {
          if (tried >> i & 1) continue;
          for (int k = 0; k < n; k++) if (WiFi.SSID(k) == nets[i].ssid) { pick = i; break; }
        }
        // None to be seen: it may be hidden, or the scan failed. Each one once, blindly.
        for (int i = 0; i < count && pick < 0; i++) if (!(tried >> i & 1)) pick = i;
        WiFi.scanDelete();
        if (pick < 0) { tried = 0; phase = P_PAUSE; since = now; break; }
        tried |= 1 << pick;
        cfg.ssid = nets[pick].ssid;
        cfg.pass = nets[pick].pass;
        join(nets[pick].ssid, nets[pick].pass);
        phase = P_JOIN;
        since = now;
        break;
      }
      case P_JOIN: if (now - since > 12000) startScan(now); break;
      case P_PAUSE: if (now - since > 10000) startScan(now); break;
    }
  }

  // ---- the sign-in page ----

  enum Net_ : uint8_t { N_UNKNOWN, N_OPEN, N_PORTAL };
  volatile uint8_t internet = N_UNKNOWN;   // what the last question found
  volatile bool asked = false;             // a new answer, for loop()
  volatile uint32_t askAt = 0;             // when to ask next (0 = not)
  volatile uint8_t misses = 0;
  bool relay = false;                      // the access point for the phone is on
  bool byHand = false;                     // from the menu: not closed because the internet answers
  bool gaveUp = false;                     // 15 minutes without a sign-in: not again by itself
  uint32_t relayAt = 0;
  char relayPass[12] = "";

  /** One question, in its own task (it may take seconds). */
  static uint8_t ask() {
    static const char Host[] = "connectivitycheck.gstatic.com";
    WiFiClient c;
    if (!c.connect(Host, 80, 4000)) return N_UNKNOWN;
    c.printf("GET /generate_204 HTTP/1.1\r\nHost: %s\r\nUser-Agent: phosphor\r\nConnection: close\r\n\r\n", Host);
    char line[32] = "";
    size_t n = 0;
    uint32_t t0 = millis();
    while (n < 12 && millis() - t0 < 5000) {
      int ch = c.read();
      if (ch < 0) { if (!c.connected()) break; delay(10); continue; }
      line[n++] = ch;
    }
    c.stop();
    if (n < 12 || strncmp(line, "HTTP/", 5)) return N_UNKNOWN;
    int code = atoi(line + 9);
    if (code == 204) return N_OPEN;
    return (code >= 200 && code < 400) || code == 511 ? N_PORTAL : N_UNKNOWN;   // 511: "network authentication required"
  }
  static void task(void *a) {
    Wlan *w = (Wlan *)a;
    for (;;) {
      vTaskDelay(pdMS_TO_TICKS(500));
      if (!w->askAt || (int32_t)(millis() - w->askAt) < 0 || WiFi.status() != WL_CONNECTED) continue;
      w->askAt = 0;
      w->internet = ask();
      w->asked = true;
    }
  }
  void begin() {
    // Its stack in PSRAM: it never touches the flash, and the internal RAM is scarce. Without PSRAM, inside.
    static StaticTask_t tcb;
    uint8_t *stack = (uint8_t *)heap_caps_malloc(6144, MALLOC_CAP_SPIRAM);
    if (stack) xTaskCreateStaticPinnedToCore(task, "online", 6144, this, 1, (StackType_t *)stack, &tcb, 0);
    else xTaskCreatePinnedToCore(task, "online", 4096, this, 1, nullptr, 0);
  }

  bool startRelay(bool hand) {
    if (relay || g_apMode || WiFi.status() != WL_CONNECTED) return relay;
    if (!relayPass[0]) snprintf(relayPass, sizeof relayPass, "%08lu", (unsigned long)(esp_random() % 100000000u));
    IPAddress sta = WiFi.localIP(), dns = WiFi.dnsIP();
    if ((uint32_t)dns == 0) dns = WiFi.gatewayIP();
    // Not the network it is in itself.
    IPAddress ip = sta[0] == 192 && sta[1] == 168 && sta[2] == 71 ? IPAddress(172, 22, 71, 1) : IPAddress(192, 168, 71, 1);
    bool ok = WiFi.mode(WIFI_AP_STA) && WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0)) &&
              WiFi.softAP(g_apName, relayPass, WiFi.channel(), 0, 2);
    if (ok) {
      // The phone asks the network's own name server, not this board.
      esp_netif_t *n = WiFi.AP.netif();
      esp_netif_dns_info_t d = {};
      d.ip.type = ESP_IPADDR_TYPE_V4;
      d.ip.u_addr.ip4.addr = (uint32_t)dns;
      uint8_t offer = OFFER_DNS;
      esp_netif_dhcps_stop(n);
      esp_netif_dhcps_option(n, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof offer);
      esp_netif_set_dns_info(n, ESP_NETIF_DNS_MAIN, &d);
      esp_netif_dhcps_start(n);
      ok = WiFi.AP.enableNAPT(true);
    }
    if (!ok) { Serial.println("[net] sign-in access point failed"); WiFi.mode(WIFI_STA); return false; }
    WiFi.setSleep(false);
    relay = true;
    byHand = hand;
    relayAt = millis();
    askAt = relayAt | 1;
    Serial.printf("[net] sign-in: access point %s on, heap %u\n", g_apName, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return true;
  }
  void stopRelay() {
    if (!relay) return;
    relay = byHand = false;
    WiFi.AP.enableNAPT(false);
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    Serial.println("[net] sign-in access point off");
  }

  /** From Net::loop: acts on the answers. */
  void watch(uint32_t now) {
    static bool was = false;
    bool on = WiFi.status() == WL_CONNECTED;
    if (on != was) {
      was = on;
      internet = N_UNKNOWN;
      asked = false;
      misses = 0;
      gaveUp = false;
      askAt = on ? (now + 2000) | 1 : 0;
    }
    if (relay && now - relayAt > 15 * 60000u) { gaveUp = !byHand; stopRelay(); }
    if (!asked) return;
    asked = false;
    int i = find(cfg.ssid.c_str());
    if (internet == N_PORTAL) {
      if (i >= 0 && !nets[i].portal) { nets[i].portal = 1; save(); }
      if (!relay && !gaveUp) startRelay(false);
      if (relay) byHand = false;           // a page is there: closes once it is accepted
      askAt = (now + (relay ? 4000 : 60000)) | 1;
    } else if (internet == N_OPEN) {
      if (relay && !byHand) { stopRelay(); toast("Signed in"); }
      gaveUp = false;
      misses = 0;
      if (relay) askAt = (now + 10000) | 1;
      else if (i >= 0 && nets[i].portal) askAt = (now + 5 * 60000) | 1;   // the permission may run out
    } else if (relay || misses < 4) {
      misses = min(misses + 1, 100);
      askAt = (now + (relay ? 4000 : 10000)) | 1;
    } else if (i >= 0 && nets[i].portal) askAt = (now + 5 * 60000) | 1;
  }
};
static Wlan wlan;
