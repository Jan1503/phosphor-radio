// Network: Wi-Fi (station, or a set-up access point), PixTone on UDP 7779, web page and /status on 5000.
#pragma once

bool g_apMode = false;
char g_apName[40];

static const uint32_t MagicPton = 0x4E4F5450, MagicVol = 0x4C4F5656, MagicTitle = 0x54495456;
static const uint32_t MagicClock = 0x4B4C4356, MagicPlay = 0x594C5056, MagicSet = 0x54455356;
static const uint32_t MagicKey = 0x59454B56;

static const char PageHtml[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>verpixeld speaker</title>
<style>body{font:15px system-ui,sans-serif;background:#111;color:#ddd;margin:0;padding:16px;max-width:560px}
h1{font-size:20px;margin:0 0 12px}fieldset{border:1px solid #333;border-radius:8px;margin:0 0 14px;padding:10px 12px}
legend{color:#8ab}label{display:flex;justify-content:space-between;align-items:center;gap:10px;margin:6px 0}
input,select,button{font:inherit;background:#222;color:#ddd;border:1px solid #444;border-radius:6px;padding:5px 8px}
input[type=range]{flex:1}button{cursor:pointer}.k{color:#888}#st{white-space:pre-wrap;font:13px monospace;color:#9c9}
</style></head><body><h1 id="h">verpixeld speaker</h1>
<fieldset><legend>Now</legend><div id="st">...</div></fieldset>
<fieldset><legend>Sound</legend>
<label>Volume <input type="range" id="vol" min="0" max="100"><span id="vv"></span></label>
<label>Mute <input type="checkbox" id="mute"></label>
<label>Jitter cushion at start (ms) <input type="number" id="cush" min="40" max="300" style="width:80px"></label>
<label>Second copy of each packet after (ms, 0 = off; from the next track) <input type="number" id="dupms" min="0" max="225" style="width:80px"></label>
<label>Stereo (two amps; off = one amp, mono, restart) <input type="checkbox" id="stereo"></label>
<label>Test tone <span><button onclick="set('tone','l')">Left</button> <button onclick="set('tone','r')">Right</button></span></label></fieldset>
<fieldset><legend>Display (Noritake VFD)</legend>
<label>Connected <input type="checkbox" id="vfd"></label>
<label>Brightness (0 = brightest) <input type="number" id="vfdb" min="0" max="15" style="width:70px"></label>
<label>Clock kHz (500 with loose wires, 2000 soldered) <input type="number" id="vfdk" min="100" max="5000" style="width:90px"></label></fieldset>
<fieldset><legend>Rotary encoder</legend>
<label>Steps per detent <select id="encs"><option>1</option><option>2</option><option>4</option></select></label>
<label>Reverse <input type="checkbox" id="encr"></label></fieldset>
<fieldset><legend>Wi-Fi</legend><label>Network <select id="ssid" style="flex:1"></select>
<button onclick="scan()">Scan</button></label><label>Password <input type="password" id="pass" style="flex:1"></label>
<button onclick="wifi()">Connect and restart</button></fieldset>
<fieldset><legend>System</legend><label>Name <input id="name" placeholder="verpixeld-speaker-xxxx"></label>
<label>Firmware <input type="file" id="fw" accept=".bin"><button onclick="upd()">Update</button></label>
<button onclick="fetch('/reboot',{method:'POST'})">Restart</button> <span class="k" id="msg"></span></fieldset>
<script>
const $=id=>document.getElementById(id);let busy=false,first=true;
function show(s){$('h').textContent=s.host;$('st').textContent=
`${s.ip}  ${s.ssid} ${s.rssi} dBm  up ${s.up} s  ${s.ver}\n${s.live?'playing':'idle'}  fill ${s.fillMs} ms  target ${s.lat} ms\n`+
`underruns ${s.underrun}  overruns ${s.overrun}  lost ${s.lost}  packets ${s.packets}\n`+
`gaps ${s.holes}  filled by copies ${s.filled}  copies ${s.dups}  late ${s.late}\n${s.title||''}`;
$('vv').textContent=s.vol;if(first||document.activeElement!==$('vol'))$('vol').value=s.vol;
if(first){$('mute').checked=!!s.mute;$('cush').value=s.cush;$('vfd').checked=!!s.vfd;$('vfdb').value=s.vfdb;
$('vfdk').value=s.vfdk;$('encs').value=s.encs;$('encr').checked=!!s.encr;$('name').value=s.name;$('stereo').checked=!!s.stereo;$('dupms').value=s.dupms;
if(!$('ssid').options.length){const o=document.createElement('option');o.textContent=s.ssid||'';$('ssid').appendChild(o)}first=false}}
function poll(){if(!busy)fetch('/status').then(r=>r.json()).then(show).catch(()=>{})}
function set(k,v){fetch('/set?'+k+'='+encodeURIComponent(v),{method:'POST'}).then(r=>r.json()).then(show)}
$('vol').oninput=e=>set('vol',e.target.value);$('mute').onchange=e=>set('mute',e.target.checked?1:0);
for(const k of['cush','vfdb','vfdk','encs','name','dupms'])$(k).onchange=e=>set(k,e.target.value);
for(const k of['vfd','encr','stereo'])$(k).onchange=e=>set(k,e.target.checked?1:0);
function scan(){$('msg').textContent='scanning...';fetch('/scan').then(r=>r.json()).then(l=>{$('ssid').innerHTML='';
for(const n of l){const o=document.createElement('option');o.value=n.ssid;o.textContent=`${n.ssid} (${n.rssi} dBm${n.lock?', locked':''})`;$('ssid').appendChild(o)}
$('msg').textContent=''})}
function wifi(){const b=new URLSearchParams({ssid:$('ssid').value,pass:$('pass').value});
fetch('/wifi',{method:'POST',body:b}).then(()=>$('msg').textContent='restarting, find it in your network')}
function upd(){const f=$('fw').files[0];if(!f)return;busy=true;$('msg').textContent='uploading...';const d=new FormData();d.append('fw',f);
fetch('/upload',{method:'POST',body:d}).then(r=>r.text()).then(t=>{$('msg').textContent=t;setTimeout(()=>{busy=false},8000)})}
poll();setInterval(poll,1000);
</script></body></html>)HTML";

struct Net {
  AsyncUDP udp;
  WebServer *web = nullptr;
  DNSServer dns;
  IPAddress peerIp;  uint16_t peerPort = 0;    // the PTON sender: feedback goes there
  IPAddress ctlIp;   uint16_t ctlPort = 0;     // the VPLY sender: keys go there
  uint8_t keySeq = 0;
  struct Pending { uint8_t b[10]; uint8_t left = 0; uint32_t at = 0; } pend[4];
  uint32_t feedbackAt = 0, startedAt = 0;
  bool everConnected = false, servicesUp = false;
  bool updateOk = false;

  void begin(bool forceSetup) {
    uint64_t mac = ESP.getEfuseMac();
    snprintf(g_apName, sizeof g_apName, "verpixeld-speaker-%02x%02x", (uint8_t)(mac >> 32), (uint8_t)(mac >> 40));
    WiFi.persistent(false);
    WiFi.setHostname(g_hostname);
    startedAt = millis();
    if (forceSetup || cfg.ssid.isEmpty()) startAp(false);
    else {
      WiFi.mode(WIFI_STA);
      WiFi.setSleep(false);              // power save adds 100+ ms gaps: the main reason for dropouts
      WiFi.setAutoReconnect(true);
      WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
      Serial.printf("[net] connecting to %s\n", cfg.ssid.c_str());
    }
    udp.listen(7779);
    udp.onPacket([this](AsyncUDPPacket &p) { onPacket(p); });
    startWeb(g_apMode ? 80 : 5000);
  }

  void startAp(bool keepStation) {
    g_apMode = true;
    WiFi.mode(keepStation ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAP(g_apName);
    dns.start(53, "*", WiFi.softAPIP());
    Serial.printf("[net] set-up access point %s, open http://%s\n", g_apName, WiFi.softAPIP().toString().c_str());
  }

  // ---- PixTone ----

  void onPacket(AsyncUDPPacket &p) {
    const uint8_t *d = p.data();
    size_t n = p.length();
    if (n < 4) return;
    uint32_t magic;
    memcpy(&magic, d, 4);
    if (magic == MagicPton) {
      peerIp = p.remoteIP();
      peerPort = p.remotePort();
      audio.takePacket(d, n);
      return;
    }
    switch (magic) {
      case MagicVol:
        if (n >= 6) { cfg.volume = min<uint8_t>(d[4], 100); cfg.muted = d[5] != 0; }
        break;
      case MagicTitle: {
        size_t len = min<size_t>(n - 4, sizeof host.title - 1);
        portENTER_CRITICAL(&hostMux);
        memcpy(host.title, d + 4, len);
        host.title[len] = 0;
        portEXIT_CRITICAL(&hostMux);
        break;
      }
      case MagicClock:
        if (n >= 7) {
          int32_t s = d[4] * 3600 + d[5] * 60 + d[6] - (int32_t)((millis() / 1000) % 86400);
          host.clockOffset = (s % 86400 + 86400) % 86400;
        }
        break;
      case MagicPlay:
        if (n >= 16) {
          host.state = d[4];
          host.playFlags = d[5];
          memcpy(&host.posMs, d + 8, 4);
          memcpy(&host.durMs, d + 12, 4);
          host.posAt = millis();
          ctlIp = p.remoteIP();
          ctlPort = p.remotePort();
        }
        break;
      case MagicSet:
        if (n >= 14) { host.setFlags = d[4]; host.panelBright = d[13]; }
        break;
      default:
        return;   // pictures, covers, lists: not for this board
    }
    host.lastSeen = millis();
  }

  /** A panel button to verpixeld, three times with one sequence, as the other boards do. */
  portMUX_TYPE keyMux = portMUX_INITIALIZER_UNLOCKED;   // keys come from the input task, go out from loop()

  void sendKey(uint8_t key, uint16_t arg = 0) {
    if (!ctlPort) { Serial.println("[net] key: verpixeld not seen yet"); return; }
    portENTER_CRITICAL(&keyMux);
    for (auto &k : pend) {
      if (k.left) continue;
      memcpy(k.b, &MagicKey, 4);
      k.b[4] = key;
      k.b[5] = ++keySeq;
      memcpy(k.b + 6, &arg, 2);
      k.b[8] = 0;
      k.b[9] = 0;
      k.at = millis();
      k.left = 3;
      break;
    }
    portEXIT_CRITICAL(&keyMux);
  }

  void sendFeedback() {
    if (!peerPort) return;
    uint8_t b[12];
    uint16_t fill = (uint16_t)min<uint32_t>(audio.w - audio.r, 65535);
    uint16_t und = (uint16_t)audio.underruns, ovr = (uint16_t)audio.overruns;
    uint16_t flags = (audio.live ? 1 : 0) | (WiFi.status() == WL_CONNECTED ? 2 : 0) | (effectiveMute() ? 4 : 0);
    memcpy(b, &MagicPton, 4);
    memcpy(b + 4, &fill, 2);
    memcpy(b + 6, &und, 2);
    memcpy(b + 8, &ovr, 2);
    memcpy(b + 10, &flags, 2);
    udp.writeTo(b, sizeof b, peerIp, peerPort);
  }

  // ---- web ----

  static void jsonEscape(String &out, const char *s) {
    for (; *s; s++) {
      char c = *s;
      if (c == '"' || c == '\\') { out += '\\'; out += c; }
      else if ((uint8_t)c < 0x20) out += ' ';
      else out += c;
    }
  }

  String statusJson() {
    char t[100];
    portENTER_CRITICAL(&hostMux);
    memcpy(t, host.title, sizeof t);
    portEXIT_CRITICAL(&hostMux);
    String ip = g_apMode && WiFi.status() != WL_CONNECTED ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    String j;
    j.reserve(640);
    j += "{\"kind\":\"verpixeld-audio\",\"board\":\"esp32-speaker\",\"host\":\"";
    jsonEscape(j, g_hostname);
    j += "\",\"name\":\""; jsonEscape(j, cfg.name.c_str());
    j += "\",\"ip\":\"" + ip + "\",\"ver\":\"" FW_VERSION "\",\"udp\":7779,\"web\":5000";
    // 1: a small text screen (title, clock); 0: none. verpixeld sends neither pictures nor lists.
    j += ",\"screen\":" + String(cfg.vfd ? 1 : 0);
    j += ",\"vol\":" + String(effectiveVolume()) + ",\"mute\":" + String(effectiveMute() ? 1 : 0);
    j += ",\"up\":" + String(millis() / 1000) + ",\"live\":" + String(audio.live ? 1 : 0);
    j += ",\"fill\":" + String(audio.w - audio.r) + ",\"fillMs\":" + String(audio.fillMs());
    j += ",\"lat\":" + String(audio.targetMs) + ",\"underrun\":" + String(audio.underruns);
    j += ",\"overrun\":" + String(audio.overruns) + ",\"lost\":" + String(audio.lost());
    // Gaps Wi-Fi opened, how many a later copy filled, copies dropped, packets that came too late.
    j += ",\"holes\":" + String(audio.holes) + ",\"filled\":" + String(audio.filled);
    j += ",\"dups\":" + String(audio.dups) + ",\"late\":" + String(audio.late);
    // Ask verpixeld for every audio packet twice (Wi-Fi): the copy fills what the first one lost. The
    // distance applies from the next track (verpixeld sets up the sender when a track starts).
    j += ",\"dup\":" + String(cfg.dupMs ? 1 : 0) + ",\"dupms\":" + String(cfg.dupMs);
    j += ",\"packets\":" + String(audio.packets) + ",\"rssi\":" + String(WiFi.RSSI());
    j += ",\"ssid\":\""; jsonEscape(j, cfg.ssid.c_str());
    j += "\",\"title\":\""; jsonEscape(j, t);
    j += "\",\"vfd\":" + String(cfg.vfd ? 1 : 0) + ",\"vfdb\":" + String(cfg.vfdBright);
    j += ",\"vfdk\":" + String(cfg.vfdKhz) + ",\"encs\":" + String(cfg.encSteps);
    j += ",\"encr\":" + String(cfg.encReverse ? 1 : 0) + ",\"cush\":" + String(cfg.cushionStart);
    j += ",\"stereo\":" + String(cfg.stereo ? 1 : 0) + "}";
    return j;
  }

  void startWeb(uint16_t port) {
    web = new WebServer(port);
    web->on("/", HTTP_GET, [this]() { web->send_P(200, "text/html", PageHtml); });
    web->on("/status", HTTP_GET, [this]() {
      web->sendHeader("Access-Control-Allow-Origin", "*");
      web->send(200, "application/json", statusJson());
    });
    web->on("/scan", HTTP_GET, [this]() {
      int n = WiFi.scanNetworks();
      String j = "[";
      for (int i = 0; i < n; i++) {
        if (i) j += ',';
        j += "{\"ssid\":\""; jsonEscape(j, WiFi.SSID(i).c_str());
        j += "\",\"rssi\":" + String(WiFi.RSSI(i)) + ",\"lock\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? 1 : 0) + "}";
      }
      j += "]";
      web->send(200, "application/json", j);
    });
    web->on("/set", HTTP_POST, [this]() {
      bool save = false;
      if (web->hasArg("vol")) setOwnVolume(web->arg("vol").toInt());
      if (web->hasArg("mute")) setOwnMute(web->arg("mute").toInt() != 0);
      if (web->hasArg("cush")) { cfg.cushionStart = constrain(web->arg("cush").toInt(), 40, 300); save = true; }
      if (web->hasArg("vfd")) { cfg.vfd = web->arg("vfd").toInt() != 0; save = true; if (cfg.vfd && !vfd.ready) vfd.begin(); }
      if (web->hasArg("vfdb")) { cfg.vfdBright = constrain(web->arg("vfdb").toInt(), 0, 15); save = true; }
      if (web->hasArg("vfdk")) { cfg.vfdKhz = constrain(web->arg("vfdk").toInt(), 100, 5000); vfd.updateTiming(); save = true; }
      if (web->hasArg("encs")) { cfg.encSteps = constrain(web->arg("encs").toInt(), 1, 4); save = true; }
      if (web->hasArg("encr")) { cfg.encReverse = web->arg("encr").toInt() != 0; save = true; }
      if (web->hasArg("name")) { cfg.name = web->arg("name"); cfg.name.trim(); save = true; }
      if (web->hasArg("stereo")) { cfg.stereo = web->arg("stereo").toInt() != 0; save = true; }
      if (web->hasArg("dupms")) { int v = web->arg("dupms").toInt(); cfg.dupMs = v <= 0 ? 0 : constrain(v, 8, 225); save = true; }
      if (web->hasArg("tone")) { String t = web->arg("tone"); audio.tone(t == "l" ? 1 : t == "r" ? 2 : 3); }
      if (save) saveSettings();
      web->send(200, "application/json", statusJson());
    });
    web->on("/wifi", HTTP_POST, [this]() {
      cfg.ssid = web->arg("ssid");
      cfg.pass = web->arg("pass");
      saveSettings();
      web->send(200, "text/plain", "saved, restarting");
      delay(500);
      ESP.restart();
    });
    web->on("/reboot", HTTP_POST, [this]() { web->send(200, "text/plain", "restarting"); delay(300); ESP.restart(); });
    // curl -H "Expect:" --data-binary @fw.bin http://<ip>:5000/update  (raw body)
    web->on("/update", HTTP_POST, [this]() { finishUpdate(); }, [this]() {
      HTTPRaw &raw = web->raw();
      if (raw.status == RAW_START) startUpdate();
      else if (raw.status == RAW_WRITE) writeUpdate(raw.buf, raw.currentSize);
      else if (raw.status == RAW_END) endUpdate(raw.totalSize);
    });
    // The page's file field (multipart).
    web->on("/upload", HTTP_POST, [this]() { finishUpdate(); }, [this]() {
      HTTPUpload &up = web->upload();
      if (up.status == UPLOAD_FILE_START) startUpdate();
      else if (up.status == UPLOAD_FILE_WRITE) writeUpdate(up.buf, up.currentSize);
      else if (up.status == UPLOAD_FILE_END) endUpdate(up.totalSize);
    });
    web->onNotFound([this]() {
      if (g_apMode) { web->sendHeader("Location", "http://192.168.4.1/"); web->send(302, "text/plain", ""); }
      else web->send(404, "text/plain", "not found");
    });
    web->begin();
  }

  void startUpdate() {
    updateOk = false;
    Serial.println("[ota] start");
    vfd.splash("Update", "do not switch off");
    Update.begin(UPDATE_SIZE_UNKNOWN);
  }
  void writeUpdate(uint8_t *buf, size_t n) {
    if (Update.write(buf, n) != n) Serial.printf("[ota] write failed: %s\n", Update.errorString());
  }
  void endUpdate(size_t total) {
    updateOk = Update.end(true);
    Serial.printf("[ota] %u bytes, %s\n", (unsigned)total, updateOk ? "ok" : Update.errorString());
  }
  void finishUpdate() {
    web->send(200, "text/plain", updateOk ? "OK, restarting" : String("FAILED: ") + Update.errorString());
    if (updateOk) { delay(500); ESP.restart(); }
  }

  void loop() {
    if (web) web->handleClient();
    if (g_apMode) dns.processNextRequest();
    uint32_t now = millis();

    if (WiFi.status() == WL_CONNECTED) {
      if (!everConnected) {
        everConnected = true;
        Serial.printf("[net] %s on %s, %d dBm\n", WiFi.localIP().toString().c_str(), cfg.ssid.c_str(), WiFi.RSSI());
        // Set-up access point running next to it (no connection at first): close it, web back on 5000.
        if (g_apMode && !cfg.ssid.isEmpty()) {
          g_apMode = false;
          dns.stop();
          WiFi.softAPdisconnect(true);
          WiFi.mode(WIFI_STA);
          WiFi.setSleep(false);
          web->stop();
          delete web;
          startWeb(5000);
        }
      }
      if (!servicesUp) {
        servicesUp = true;
        MDNS.begin(g_hostname);
        MDNS.addService("http", "tcp", 5000);
      }
    } else if (!g_apMode && !everConnected && now - startedAt > 30000) {
      // No connection after 30 s: offer the set-up page and keep trying.
      Serial.println("[net] no Wi-Fi after 30 s, set-up access point on as well");
      startAp(true);
      web->stop();
      delete web;
      startWeb(80);
    }

    if (now - feedbackAt >= 100) {
      feedbackAt = now;
      sendFeedback();
    }
    for (auto &k : pend) {
      uint8_t b[10];
      portENTER_CRITICAL(&keyMux);
      bool due = k.left && (int32_t)(now - k.at) >= 0;
      if (due) { memcpy(b, k.b, sizeof b); k.left--; k.at = now + 25; }
      portEXIT_CRITICAL(&keyMux);
      if (due) udp.writeTo(b, sizeof b, ctlIp, ctlPort);
    }
  }
};
static Net net;
