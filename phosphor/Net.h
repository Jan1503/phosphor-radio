// Network: Wi-Fi (station, or a set-up access point), PixTone on UDP 7779, web page and /status on 5000.
#pragma once

bool g_apMode = false;
char g_apName[40];

// Wi-Fi diagnostics: disconnects with their reason, the access point it is on and how often it changed.
static volatile uint32_t g_wifiDrops = 0, g_wifiDropReason = 0, g_wifiDropAt = 0, g_apChanges = 0;
static char g_wifiLog[6][48];
static volatile uint8_t g_wifiLogPos = 0;
static uint8_t g_lastBssid[6];

static void wifiNote(const char *text) {
  uint8_t i = g_wifiLogPos++ % 6;
  snprintf(g_wifiLog[i], sizeof g_wifiLog[i], "%lu s %s", (unsigned long)(millis() / 1000), text);
  Serial.printf("[wifi] %s\n", text);
}

static const uint32_t MagicPton = 0x4E4F5450, MagicVol = 0x4C4F5656, MagicTitle = 0x54495456;
static const uint32_t MagicClock = 0x4B4C4356, MagicPlay = 0x594C5056, MagicSet = 0x54455356;
static const uint32_t MagicKey = 0x59454B56, MagicList = 0x54534C56, MagicListLong = 0x58534C56;
static const uint32_t MagicSpc = 0x43505356;

static const char PageHtml[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Phosphor</title>
<style>body{font:15px system-ui,sans-serif;background:#111;color:#ddd;margin:0;padding:16px;max-width:560px}
h1{font-size:20px;margin:0 0 12px}fieldset{border:1px solid #333;border-radius:8px;margin:0 0 14px;padding:10px 12px}
legend{color:#8ab}label{display:flex;justify-content:space-between;align-items:center;gap:10px;margin:6px 0}
input,select,button{font:inherit;background:#222;color:#ddd;border:1px solid #444;border-radius:6px;padding:5px 8px}
input[type=range]{flex:1}button{cursor:pointer}.k{color:#888}#st{white-space:pre-wrap;font:13px monospace;color:#9c9}
</style></head><body><h1 id="h">Phosphor</h1>
<fieldset><legend>Now</legend><div id="st">...</div></fieldset>
<fieldset><legend>Radio</legend>
<label>Source <span><button id="srcV" onclick="rc({src:'v'})">verpixeld</button> <button id="srcR" onclick="rc({src:'r'})">Radio</button></span></label>
<div id="rnow" class="k">...</div>
<label>Play / stop <span><button onclick="rc({play:1})">Play</button> <button onclick="rc({stop:1})">Stop</button></span></label>
<div id="favs"></div>
<label>Add <input id="rn" placeholder="name" style="width:30%"><input id="ru" placeholder="http://..." style="flex:1"><button onclick="rc({add:1,name:$('rn').value,url:$('ru').value})">+</button></label>
<label>Search radio-browser.info <input id="rq" placeholder="name, e.g. NDR" style="flex:1" onkeydown="if(event.key==='Enter')rsearch()"><button onclick="rsearch()">Search</button></label>
<div id="found"></div></fieldset>
<fieldset><legend>Alarm and sleep</legend><div id="alarms"></div>
<label>Sleep timer <span><span id="slp" class="k"></span> <button onclick="ac({sleep:1})">next step</button></span></label>
<label>Standby <span><button onclick="ac({standby:1})">On</button> <button onclick="ac({standby:0})">Off</button></span></label></fieldset>
<fieldset><legend>Sound</legend>
<label>Volume <input type="range" id="vol" min="0" max="100"><span id="vv"></span></label>
<label>Mute <input type="checkbox" id="mute"></label>
<label>Jitter cushion at start (ms) <input type="number" id="cush" min="40" max="300" style="width:80px"></label>
<label>Second copy of each packet after (ms, 0 = off; from the next track) <input type="number" id="dupms" min="0" max="225" style="width:80px"></label>
<label>Bass (dB) <input type="number" id="bass" min="-6" max="6" style="width:70px"></label>
<label>Bass at <select id="bassf"><option value="80">80 Hz</option><option value="120">120 Hz</option><option value="160">160 Hz</option><option value="200">200 Hz</option><option value="250">250 Hz</option></select></label>
<label>Treble (dB, shelf at 4 kHz) <input type="number" id="treble" min="-6" max="6" style="width:70px"></label>
<label>Stereo (two amps, or one amp mixing L+R itself with a stereo line out; off = one amp, mono, restart) <input type="checkbox" id="stereo"></label>
<label>Speaker (off = line out only) <input type="checkbox" id="speaker"></label>
<label>Wi-Fi 802.11b/g only (no aggregation; restart) <input type="checkbox" id="bg"></label>
<label>Test tone <span><button onclick="set('tone','l')">Left</button> <button onclick="set('tone','r')">Right</button></span></label></fieldset>
<fieldset><legend>Display (Noritake VFD)</legend>
<label>Connected <input type="checkbox" id="vfd"></label>
<label>Brightness (0 = brightest) <input type="number" id="vfdb" min="0" max="15" style="width:70px"></label>
<label>Clock kHz (500 with loose wires, 2000 soldered) <input type="number" id="vfdk" min="100" max="5000" style="width:90px"></label>
<label>View <select id="view"></select></label>
<label>Animation <select id="anim"></select></label>
<label>Animation after <select id="animaft"><option value="1">1 min</option><option value="2">2 min</option><option value="5">5 min</option><option value="10">10 min</option><option value="15">15 min</option><option value="30">30 min</option></select></label>
<label>Animations change <select id="scmin"><option value="0">no</option><option value="1">every minute</option><option value="5">every 5 min</option><option value="15">every 15 min</option><option value="30">every 30 min</option></select></label>
<label>Darker at night (22-7 h) <input type="checkbox" id="night"></label>
<label>Station logos on Now playing (radio) <input type="checkbox" id="logos"></label>
<label>Weather for (town, empty = none) <input id="wxplace" placeholder="e.g. Hamburg"></label>
<div id="wx" class="k"></div></fieldset>
<fieldset><legend>Songs played</legend><div id="songs" class="k">...</div></fieldset>
<fieldset><legend>Rotary encoder</legend>
<label>Steps per detent <select id="encs"><option>1</option><option>2</option><option>4</option></select></label>
<label>Reverse <input type="checkbox" id="encr"></label></fieldset>
<fieldset><legend>Wi-Fi</legend><label>Network <select id="ssid" style="flex:1"></select>
<button onclick="scan()">Scan</button></label><label>Password <input type="password" id="pass" style="flex:1"></label>
<button onclick="wifi()">Connect and restart</button></fieldset>
<fieldset><legend>System</legend><label>Name <input id="name" placeholder="phosphor-xxxx"></label>
<label>Firmware <input type="file" id="fw" accept=".bin"><button onclick="upd()">Update</button></label>
<button onclick="fetch('/reboot',{method:'POST'})">Restart</button> <span class="k" id="msg"></span></fieldset>
<script>
const $=id=>document.getElementById(id);let busy=false,first=true;
function show(s){$('h').textContent=s.host;$('st').textContent=
`${s.ip}  ${s.ssid} ${s.rssi} dBm  ch ${s.channel}  AP ${s.bssid}  up ${s.up} s  ${s.ver}\n`+
`Wi-Fi drops ${s.drops} (last reason ${s.dropReason}, ${s.dropAgo} s ago)  AP changes ${s.apChanges}  heap ${s.heap} (min ${s.heapMin})\n`+
`${(s.wifiLog||[]).join('  |  ')}\n${s.live?'playing':'idle'}  fill ${s.fillMs} ms  target ${s.lat} ms\n`+
`underruns ${s.underrun}  overruns ${s.overrun}  lost ${s.lost}  packets ${s.packets}\n`+
`gaps ${s.holes}  filled by copies ${s.filled}  copies ${s.dups}  late ${s.late}\n${s.title||''}`+(s.pics?`\npictures: ${s.pics}`:'');
if(s.wx)$('wx').textContent=s.wx.err?s.wx.err:s.wx.valid?`${s.wx.found}: ${s.wx.temp} °C, code ${s.wx.code}`:(s.wx.place?'asking ...':'');
$('vv').textContent=s.vol;if(first||document.activeElement!==$('vol'))$('vol').value=s.vol;
if(first){$('mute').checked=!!s.mute;$('cush').value=s.cush;$('vfd').checked=!!s.vfd;$('vfdb').value=s.vfdb;
$('vfdk').value=s.vfdk;$('encs').value=s.encs;$('encr').checked=!!s.encr;$('name').value=s.name;$('stereo').checked=!!s.stereo;$('speaker').checked=!!s.speaker;$('bg').checked=!!s.bg;$('dupms').value=s.dupms;$('bass').value=s.bass;$('bassf').value=s.bassf;$('treble').value=s.treble;
const vs=s.views||[];$('view').innerHTML=vs.slice(0,7).map((n,i)=>`<option value="${i}">${n}</option>`).join('');$('view').value=s.view;$('anim').innerHTML='<option value="0">off</option>'+vs.slice(7).map((n,i)=>`<option value="${i+1}">${n}</option>`).join('');$('anim').value=s.anim;$('animaft').value=s.animaft;$('scmin').value=s.scmin;$('night').checked=!!s.night;$('logos').checked=!!s.logos;$('wxplace').value=s.wx?s.wx.place:'';
if(!$('ssid').options.length){const o=document.createElement('option');o.textContent=s.ssid||'';$('ssid').appendChild(o)}first=false}}
function poll(){if(!busy)fetch('/status').then(r=>r.json()).then(show).catch(()=>{})}
function set(k,v){fetch('/set?'+k+'='+encodeURIComponent(v),{method:'POST'}).then(r=>r.json()).then(show)}
$('vol').oninput=e=>set('vol',e.target.value);$('mute').onchange=e=>set('mute',e.target.checked?1:0);
for(const k of['cush','vfdb','vfdk','encs','name','dupms','scmin','anim','animaft','wxplace','bass','bassf','treble'])$(k).onchange=e=>set(k,e.target.value);
$('view').onchange=e=>fetch('/view?n='+e.target.value,{method:'POST'});
for(const k of['vfd','encr','stereo','speaker','bg','night','logos'])$(k).onchange=e=>set(k,e.target.checked?1:0);
function scan(){$('msg').textContent='scanning...';fetch('/scan').then(r=>r.json()).then(l=>{$('ssid').innerHTML='';
for(const n of l){const o=document.createElement('option');o.value=n.ssid;o.textContent=`${n.ssid} (${n.rssi} dBm${n.lock?', locked':''})`;$('ssid').appendChild(o)}
$('msg').textContent=''})}
function wifi(){const b=new URLSearchParams({ssid:$('ssid').value,pass:$('pass').value});
fetch('/wifi',{method:'POST',body:b}).then(()=>$('msg').textContent='restarting, find it in your network')}
function upd(){const f=$('fw').files[0];if(!f)return;busy=true;$('msg').textContent='uploading...';const d=new FormData();d.append('fw',f);
fetch('/upload',{method:'POST',body:d}).then(r=>r.text()).then(t=>{$('msg').textContent=t;setTimeout(()=>{busy=false},8000)})}
function esc(t){return String(t).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}
function rshow(r){$('srcV').style.borderColor=r.source?'#444':'#8ab';$('srcR').style.borderColor=r.source?'#8ab':'#444';
$('rnow').textContent=r.source==2?'AirPlay plays':r.source?`${r.playing?(r.live?'playing':'tuning'):'stopped'}: ${r.station} ${r.title?'- '+r.title:''} ${r.codec||''} ${r.bitrate?r.bitrate+' kbit/s':''} ${r.rate} Hz ${r.error?'('+r.error+')':''}`:'verpixeld plays';
let h='';r.favs.forEach((f,i)=>{h+=`<label><span>${i===r.fav&&r.playing?'&#9654; ':''}${esc(f.name)}</span><span>`+
`<button onclick="rc({fav:${i}})">&#9654;</button> <button onclick="rc({move:${i},d:-1})">&#8593;</button> `+
`<button onclick="rc({move:${i},d:1})">&#8595;</button> <button onclick="if(confirm('Remove?'))rc({del:${i}})">&#10005;</button></span></label>`});
$('favs').innerHTML=h||'<div class="k">no stations</div>'}
function rpoll(){if(!busy)fetch('/radio').then(r=>r.json()).then(rshow).catch(()=>{})}
function rc(o){fetch('/radio',{method:'POST',body:new URLSearchParams(o)}).then(r=>r.json()).then(rshow)}
let hits=[];
function rsearch(){const q=$('rq').value.trim();if(!q)return;$('found').textContent='searching...';
fetch('https://de1.api.radio-browser.info/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=30&name='+encodeURIComponent(q))
.then(r=>r.json()).then(l=>{hits=l.filter(s=>/mp3|aac|ogg|opus|flac/i.test(s.codec||'mp3')&&s.url_resolved);
$('found').innerHTML=hits.map((s,i)=>`<label><span>${esc(s.name.trim())} <span class="k">${esc(s.codec)} ${s.bitrate||''}</span></span><span>`+
`<button onclick="rhit(${i},0)">&#9654;</button> <button onclick="rhit(${i},1)">+</button></span></label>`).join('')||'nothing found'})
.catch(()=>$('found').textContent='radio-browser.info not reachable')}
function rhit(i,add){const s=hits[i];rc(add?{add:1,name:s.name.trim(),url:s.url_resolved}:{url:s.url_resolved,name:s.name.trim()})}
const DAYS=['every day','Mon-Fri','Sat-Sun','once'];let aEdit=false;
function ashow(a){$('slp').textContent=(a.sleep?a.sleep+' min left':'off')+(a.standby?'  (standby)':'')+(a.ringing?'  RINGING':'');
if(aEdit)return;let h='';a.alarms.forEach((x,i)=>{const t=String(Math.floor(x.min/60)).padStart(2,'0')+':'+String(x.min%60).padStart(2,'0');
let st=`<option value="-1">last station</option><option value="-2">beep</option>`+a.favs.map((f,j)=>`<option value="${j}">${esc(f)}</option>`).join('');
h+=`<label><span><input type="checkbox" id="aon${i}" ${x.on?'checked':''}> Alarm ${i+1}</span><span><input type="time" id="at${i}" value="${t}"> `+
`<select id="ad${i}">${DAYS.map((d,j)=>`<option value="${j}" ${j==x.days?'selected':''}>${d}</option>`).join('')}</select></span></label>`+
`<label><span class="k">wakes with</span><span><select id="as${i}">${st}</select> vol <input type="number" id="av${i}" min="5" max="100" value="${x.vol}" style="width:60px"> `+
`<button onclick="asave(${i})">Save</button> <button onclick="ac({test:${i}})">Try</button></span></label>`});
$('alarms').innerHTML=h;a.alarms.forEach((x,i)=>{$('as'+i).value=x.station;for(const k of['aon','at','ad','as','av'])$(k+i).onfocus=()=>aEdit=true})}
function asave(i){const t=$('at'+i).value.split(':');aEdit=false;
ac({i:i,on:$('aon'+i).checked?1:0,min:(+t[0])*60+(+t[1]),days:$('ad'+i).value,station:$('as'+i).value,vol:$('av'+i).value})}
function apoll(){if(!busy)fetch('/alarm').then(r=>r.json()).then(ashow).catch(()=>{})}
function ac(o){fetch('/alarm',{method:'POST',body:new URLSearchParams(o)}).then(r=>r.json()).then(ashow)}
function hpoll(){if(!busy)fetch('/history').then(r=>r.json()).then(l=>{$('songs').innerHTML=l.length?l.map(x=>
`<div>${esc(x.time)} <span style="color:#ddd">${esc(x.title)}</span> <span class="k">${esc(x.from)}</span></div>`).join(''):'nothing yet'}).catch(()=>{})}
hpoll();setInterval(hpoll,10000);
apoll();setInterval(apoll,3000);
rpoll();setInterval(rpoll,2000);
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
    snprintf(g_apName, sizeof g_apName, "phosphor-%02x%02x", (uint8_t)(mac >> 32), (uint8_t)(mac >> 40));
    WiFi.persistent(false);
    WiFi.setHostname(g_hostname);
    WiFi.onEvent([](arduino_event_id_t e, arduino_event_info_t info) {
      char t[48];
      if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
        g_wifiDrops++;
        g_wifiDropReason = info.wifi_sta_disconnected.reason;
        g_wifiDropAt = millis();
        snprintf(t, sizeof t, "lost, reason %u", (unsigned)info.wifi_sta_disconnected.reason);
        wifiNote(t);
      } else if (e == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
        const uint8_t *b = info.wifi_sta_connected.bssid;
        if (memcmp(b, g_lastBssid, 6) != 0) {
          if (g_lastBssid[0] | g_lastBssid[1] | g_lastBssid[2]) g_apChanges++;
          memcpy(g_lastBssid, b, 6);
        }
        snprintf(t, sizeof t, "on %02X:%02X:%02X:%02X:%02X:%02X ch %u", b[0], b[1], b[2], b[3], b[4], b[5],
                 (unsigned)info.wifi_sta_connected.channel);
        wifiNote(t);
      }
    });
    startedAt = millis();
    if (forceSetup || cfg.ssid.isEmpty()) startAp(false);
    else {
      WiFi.mode(WIFI_STA);
      WiFi.setSleep(false);              // power save adds 100+ ms gaps: the main reason for dropouts
      if (cfg.onlyBG) {
        // 802.11b/g only: no A-MPDU aggregation. ESP32 receivers stall for seconds with some newer access
        // points when aggregated frames go missing; 54 Mbit/s is plenty for 3 Mbit/s of sound.
        esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G);
      }
      WiFi.setAutoReconnect(true);
      // Scan every channel and take the strongest access point. The default takes the first one it finds,
      // starting at channel 1: with the house's access points on 1, 6 and 11 that was a far one at -85 dBm.
      WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
      WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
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
        if (n >= 14) {
          host.setFlags = d[4];
          host.wallBright = d[5];
          memcpy((void *)&host.sleepMin, d + 6, 2);
          memcpy((void *)&host.alarmMin, d + 10, 2);
          host.alarmDays = d[12];
          host.panelBright = d[13];
        }
        break;
      case MagicList:
      case MagicListLong:
        takeList(d, n, magic == MagicListLong);
        break;
      default:
        return;   // pictures, covers, lists: not for this board
    }
    host.lastSeen = millis();
  }

  /**
   * 'VLST' / 'VLSX': list u8, generation u8, total u8, first u8, count u8, active u8, default u8, pad, then
   * count names of 28 (VLST) or 96 (VLSX) bytes. Long names win while the generation stays the same.
   */
  void takeList(const uint8_t *d, size_t n, bool isLong) {
    if (n < 12) return;
    uint8_t id = d[4];
    if (id < 1 || id > 3) return;
    PanelListData &L = g_lists[id - 1];
    if (L.gen != d[5]) L.longNames = false;
    if (!isLong && L.longNames) return;
    int nameBytes = isLong ? 96 : 28;
    L.gen = d[5];
    L.total = min<uint8_t>(d[6], ListMax);
    L.active = d[9];
    L.def = d[10];
    if (isLong) L.longNames = true;
    uint8_t first = d[7], count = d[8];
    for (int i = 0; i < count; i++) {
      int idx = first + i;
      size_t off = 12 + (size_t)i * nameBytes;
      if (idx >= ListMax || off >= n) break;
      size_t len = strnlen((const char *)d + off, min<size_t>(nameBytes, n - off));
      if (len > NameLen - 1) {
        len = NameLen - 1;
        while (len > 0 && (d[off + len] & 0xC0) == 0x80) len--;   // do not cut a UTF-8 character
      }
      memcpy(L.names[idx], d + off, len);
      L.names[idx][len] = 0;
    }
  }

  /** The board's spectrum for the wall visualizer: 'VSPC', sequence u8, count u8, levels 0..255. */
  uint8_t spcSeq = 0;
  void sendSpectrum(const float *levels, int count) {
    if (!ctlPort) return;
    uint8_t b[6 + 32];
    count = min(count, 32);
    memcpy(b, &MagicSpc, 4);
    b[4] = spcSeq++;
    b[5] = (uint8_t)count;
    for (int i = 0; i < count; i++) b[6 + i] = (uint8_t)(constrain(levels[i], 0.0f, 1.0f) * 255);
    udp.writeTo(b, 6 + count, ctlIp, ctlPort);
  }

  /** A panel button to verpixeld, three times with one sequence, as the other boards do. */
  portMUX_TYPE keyMux = portMUX_INITIALIZER_UNLOCKED;   // keys come from the input task, go out from loop()

  // After play/pause: verpixeld's state should change within 3 s; if not, say so on the glass.
  volatile uint32_t keyCheckAt = 0;
  volatile uint8_t keyCheckState = 0;
  void keyCheck(uint8_t state) { keyCheckState = state; keyCheckAt = millis() + 3000; }

  void sendKey(uint8_t key, uint16_t arg = 0, uint8_t gen = 0) {
    if (!ctlPort) { Serial.println("[net] key: verpixeld not seen yet"); return; }
    portENTER_CRITICAL(&keyMux);
    for (auto &k : pend) {
      if (k.left) continue;
      memcpy(k.b, &MagicKey, 4);
      k.b[4] = key;
      k.b[5] = ++keySeq;
      memcpy(k.b + 6, &arg, 2);
      k.b[8] = gen;   // list generation, for Select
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

  String radioJson() {
    String j;
    j.reserve(2400);
    j += "{\"source\":" + String(radio.source) + ",\"available\":" + String(radio.available ? 1 : 0);
    j += ",\"playing\":" + String(radio.playing ? 1 : 0) + ",\"live\":" + String(audio.live && audio.paced ? 1 : 0);
    j += ",\"station\":\""; jsonEscape(j, radio.station);
    j += "\",\"url\":\""; jsonEscape(j, radio.url);
    j += "\",\"title\":\""; jsonEscape(j, radio.streamTitle);
    j += "\",\"codec\":\""; jsonEscape(j, radio.codec);
    j += "\",\"error\":\""; jsonEscape(j, radio.error);
    j += "\",\"bitrate\":" + String(radio.bitrate) + ",\"rate\":" + String(audio.rate);
    j += ",\"fav\":" + String(radio.favIndex) + ",\"favs\":[";
    for (int i = 0; i < radio.favCount; i++) {
      if (i) j += ',';
      j += "{\"name\":\""; jsonEscape(j, radio.favs[i].name);
      j += "\",\"url\":\""; jsonEscape(j, radio.favs[i].url);
      j += "\"}";
    }
    j += "]}";
    return j;
  }

  String alarmJson() {
    String j;
    j.reserve(1200);
    j += "{\"alarms\":[";
    for (int i = 0; i < AlarmCount; i++) {
      const AlarmSet &a = alarmClock.set[i];
      if (i) j += ',';
      j += "{\"on\":" + String(a.on ? 1 : 0) + ",\"min\":" + String(a.minute) + ",\"days\":" + String(a.days);
      j += ",\"station\":" + String(a.station) + ",\"vol\":" + String(a.volume) + "}";
    }
    char next[12];
    alarmClock.nextText(next, sizeof next);
    j += "],\"next\":\"" + String(next) + "\",\"ringing\":" + String(alarmClock.ringing ? 1 : 0);
    j += ",\"standby\":" + String(g_standby ? 1 : 0) + ",\"sleep\":" + String(alarmClock.sleepLeft());
    struct tm t;
    char now[24] = "";
    if (localTm(t)) strftime(now, sizeof now, "%Y-%m-%d %H:%M:%S", &t);
    j += ",\"time\":\"" + String(now) + "\",\"favs\":[";
    for (int i = 0; i < radio.favCount; i++) {
      if (i) j += ',';
      j += '"'; jsonEscape(j, radio.favs[i].name); j += '"';
    }
    j += "]}";
    return j;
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
    j += ",\"bssid\":\"" + WiFi.BSSIDstr() + "\",\"channel\":" + String(WiFi.channel());
    j += ",\"drops\":" + String(g_wifiDrops) + ",\"dropReason\":" + String(g_wifiDropReason);
    j += ",\"dropAgo\":" + String(g_wifiDropAt ? (millis() - g_wifiDropAt) / 1000 : 0);
    j += ",\"apChanges\":" + String(g_apChanges) + ",\"heap\":" + String(ESP.getFreeHeap());
    j += ",\"heapMin\":" + String(ESP.getMinFreeHeap()) + ",\"wifiLog\":[";
    for (int i = 0; i < 6; i++) {
      const char *l = g_wifiLog[(g_wifiLogPos + i) % 6];
      if (!l[0]) continue;
      if (j.endsWith("\"")) j += ',';
      j += '"'; jsonEscape(j, l); j += '"';
    }
    j += "]";
    j += ",\"ssid\":\""; jsonEscape(j, cfg.ssid.c_str());
    j += "\",\"title\":\""; jsonEscape(j, t);
    j += "\",\"vfd\":" + String(cfg.vfd ? 1 : 0) + ",\"vfdb\":" + String(cfg.vfdBright);
    j += ",\"vfdk\":" + String(cfg.vfdKhz) + ",\"encs\":" + String(cfg.encSteps);
    j += ",\"encr\":" + String(cfg.encReverse ? 1 : 0) + ",\"cush\":" + String(cfg.cushionStart);
    j += ",\"stereo\":" + String(cfg.stereo ? 1 : 0) + ",\"speaker\":" + String(cfg.speaker ? 1 : 0)
       + ",\"bg\":" + String(cfg.onlyBG ? 1 : 0);
    j += ",\"board\":\"" BOARD_NAME "\",\"reset\":\"" + String(resetReason()) + "\",\"fw\":\"" + String(g_fwState) + "\"";
    j += ",\"psram\":" + String(ESP.getPsramSize() / 1024) + ",\"psramFree\":" + String(ESP.getFreePsram() / 1024);
    uint8_t proto = 0;
    esp_wifi_get_protocol(WIFI_IF_STA, &proto);
    j += ",\"phy\":\"" + String((proto & WIFI_PROTOCOL_11N) ? "b/g/n" : "b/g") + "\"";
    j += ",\"source\":\"" + String(radio.source == SRC_RADIO ? "radio" : radio.source == SRC_AIRPLAY ? "airplay" : "verpixeld") + "\"";
    j += ",\"airplay\":{\"on\":" + String(airplay.available ? 1 : 0) + ",\"active\":" + String(airplay.active ? 1 : 0) + ",\"parked\":" + String(airplay.parked ? 1 : 0);
    j += ",\"streaming\":" + String(airplay.streaming ? 1 : 0) + ",\"client\":\""; jsonEscape(j, airplay.client);
    j += "\",\"title\":\""; jsonEscape(j, airplay.title);
    j += "\",\"artist\":\""; jsonEscape(j, airplay.artist);
    j += "\",\"packets\":" + String(airplay.packets) + ",\"resent\":" + String(airplay.resent);
    j += ",\"asked\":" + String(airplay.asked) + ",\"lost\":" + String(airplay.lost) + ",\"late\":" + String(airplay.late);
    j += ",\"bad\":" + String(airplay.badFrames) + ",\"drift\":" + String(airplay.drift) + ",\"pcm\":" + String(airplay.pcmSum) + "}";
    j += ",\"radio\":\""; jsonEscape(j, radio.station);
    j += "\",\"radioTitle\":\""; jsonEscape(j, radio.streamTitle);
    j += "\",\"rate\":" + String(audio.rate) + ",\"pushed\":" + String(audio.pushed);
    j += ",\"view\":" + String(cfg.view) + ",\"scmin\":" + String(cfg.sceneMin) + ",\"anim\":" + String(cfg.anim) + ",\"animaft\":" + String(cfg.animAfter) + ",\"night\":" + String(cfg.nightDim ? 1 : 0) + ",\"logos\":" + String(cfg.logos ? 1 : 0)
       + ",\"bass\":" + String(cfg.bass) + ",\"bassf\":" + String(cfg.bassHz) + ",\"treble\":" + String(cfg.treble);
    j += ",\"wx\":{\"place\":\""; jsonEscape(j, cfg.wxPlace.c_str());
    j += "\",\"found\":\""; jsonEscape(j, weather.placeShown);
    j += "\",\"err\":\""; jsonEscape(j, weather.err);
    j += "\",\"valid\":" + String(weather.valid ? 1 : 0) + ",\"temp\":" + String((float)weather.temp, 1);
    j += ",\"code\":" + String((int)weather.code) + "}";
    j += ",\"pics\":\""; jsonEscape(j, pictures.lastLog);
    j += "\"";
    j += ",\"standby\":" + String(g_standby ? 1 : 0) + ",\"views\":[";
    for (int i = 0; i < Views; i++) { if (i) j += ','; j += '"'; j += ViewNames[i]; j += '"'; }
    j += "]}";
    return j;
  }

  void startWeb(uint16_t port) {
    web = new WebServer(port);
    web->on("/", HTTP_GET, [this]() { web->send_P(200, "text/html", PageHtml); });
    // A station's logo as the display gets it (PBM, 32x32; the bits are the display's own rows), to check
    // the decoder without tuning in: /pic?url=...&name=... (asks radio-browser on the first call: call
    // again a few seconds later), /pic?cover=1 for the AirPlay cover.
    web->on("/pic", HTTP_GET, [this]() {
      uint8_t img[11 + PicBytes] = "P4\n32 32\n";
      bool ok = web->hasArg("cover") ? pictures.getCover(img + 9)
                                     : pictures.getLogo(web->arg("url").c_str(), web->arg("name").c_str(), img + 9);
      if (!ok) { web->send(202, "text/plain", String("not yet: ") + pictures.lastLog); return; }
      web->send_P(200, "image/x-portable-bitmap", (const char *)img, 9 + PicBytes);
    });
    // The start screen once more (to look at it, or for a screenshot: /screen about 2.4 s later).
    web->on("/splash", HTTP_GET, [this]() { vfd.replaySplash(); web->send(200, "text/plain", "ok"); });
    // The songs played lately (radio titles, AirPlay), the newest first.
    web->on("/history", HTTP_GET, [this]() {
      String j = "[";
      SongEntry e;
      for (int i = 0; songs.get(i, e); i++) {
        if (i) j += ',';
        j += "{\"time\":\""; jsonEscape(j, e.time);
        j += "\",\"title\":\""; jsonEscape(j, e.title);
        j += "\",\"from\":\""; jsonEscape(j, e.from);
        j += "\"}";
      }
      j += "]";
      web->sendHeader("Access-Control-Allow-Origin", "*");
      web->send(200, "application/json", j);
    });
    web->on("/status", HTTP_GET, [this]() {
      web->sendHeader("Access-Control-Allow-Origin", "*");
      web->send(200, "application/json", statusJson());
    });
#if HAS_RADIO
    web->on("/airplaylog", HTTP_GET, [this]() { web->send(200, "text/plain", airplay.logText()); });
#endif
    // The picture on the glass right now, as a PBM (P4, 128x64), for screenshots and to check a layout.
    web->on("/screen", HTTP_GET, [this]() {
      static const char hdr[] = "P4\n128 64\n";
      static uint8_t img[sizeof hdr - 1 + 1024];
      memcpy(img, hdr, sizeof hdr - 1);
      uint8_t *px = img + sizeof hdr - 1;
      memset(px, 0, 1024);
      for (int page = 0; page < 8; page++)
        for (int x = 0; x < 128; x++) {
          uint8_t col = vfd.sent[page][x];
          for (int b = 0; b < 8; b++)
            if (col & (1 << b)) {
              int y = page * 8 + b;
              px[y * 16 + x / 8] |= 0x80 >> (x & 7);
            }
        }
      web->send_P(200, "image/x-portable-bitmap", (const char *)img, sizeof img);
    });
    // Switch the view without the encoder (also from a browser): /view?n=0..12
    web->on("/view", HTTP_ANY, [this]() {
      if (web->hasArg("n")) {
        int n = constrain(web->arg("n").toInt(), 0, Views - 1);
        if (n >= FirstScene) cfg.anim = n - FirstScene + 1;   // a scene: it becomes the animation
        else cfg.view = n;
        saveSoon();
      }
      web->send(200, "text/plain", String("view ") + cfg.view + ": " + ViewNames[cfg.view % Views]);
    });
    // /preview?n=<view or scene>: shows it for 10 s while something plays, without changing a setting
    // (screenshots, a look at a scene); n=-1 ends it.
    web->on("/preview", HTTP_ANY, [this]() {
      int n = web->hasArg("n") ? web->arg("n").toInt() : -1;
      g_previewView = n >= 0 && n < Views ? n : -1;
      g_previewUntil = millis() + 10000;
      if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
      web->send(200, "text/plain", g_previewView >= 0 ? ViewNames[g_previewView] : "off");
    });
    // The knob from a browser or a script (tests, a remote): /ui?e=turn|click|double|hold|long|pressturn&d=n
    web->on("/ui", HTTP_ANY, [this]() {
      String e = web->arg("e");
      int d = web->hasArg("d") ? web->arg("d").toInt() : 1;
      Ev ev;
      if (e == "turn") ev = Ev::Turn;
      else if (e == "click") ev = Ev::Click;
      else if (e == "double") ev = Ev::Double;
      else if (e == "hold") ev = Ev::Hold;
      else if (e == "long") ev = Ev::LongHold;
      else if (e == "pressturn") ev = Ev::PressTurn;
      else { web->send(400, "text/plain", "e=turn|click|double|hold|long|pressturn"); return; }
      uiEvent(ev, d);
      if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
      web->send(200, "text/plain", "ok");
    });
    // Alarms, sleep timer, standby: GET the state; POST i=<0|1>&on=&min=&days=&station=&vol= (set an alarm),
    // test=<i> (ring now), stop=1 (alarm off), sleep=1 (next step) or sleep=<minutes>, standby=0|1.
    web->on("/alarm", HTTP_ANY, [this]() {
      if (web->method() == HTTP_POST) {
        if (web->hasArg("i")) {
          int i = constrain(web->arg("i").toInt(), 0, AlarmCount - 1);
          AlarmSet &a = alarmClock.set[i];
          if (web->hasArg("on")) a.on = web->arg("on").toInt() != 0;
          if (web->hasArg("min")) a.minute = constrain(web->arg("min").toInt(), 0, 1439);
          if (web->hasArg("days")) a.days = constrain(web->arg("days").toInt(), 0, 3);
          if (web->hasArg("station")) a.station = constrain(web->arg("station").toInt(), -2, radio.favCount - 1);
          if (web->hasArg("vol")) a.volume = constrain(web->arg("vol").toInt(), 5, 100);
          alarmClock.save();
        }
        if (web->hasArg("test")) alarmClock.ring(constrain(web->arg("test").toInt(), 0, AlarmCount - 1));
        if (web->hasArg("stop")) {   // off, a snooze too
          alarmClock.stopRinging(false);
          alarmClock.snoozeIdx = -1;
          alarmClock.snoozeUntil = 0;
        }
        if (web->hasArg("sleep")) {
          int m = web->arg("sleep").toInt();
          if (m <= 1) alarmClock.stepSleep();
          else { alarmClock.sleepMin = m; alarmClock.sleepEnd = millis() + m * 60000u; }
        }
        if (web->hasArg("standby")) { if (web->arg("standby").toInt()) alarmClock.enterStandby(); else alarmClock.wake(); }
        if (g_vfdTask) xTaskNotifyGive(g_vfdTask);
      }
      web->send(200, "application/json", alarmJson());
    });
    // The radio: GET state and favorites; POST src=v|r, play=1, stop=1, fav=<i>, url=&name= (play),
    // add=1&name=&url=, del=<i>, move=<i>&d=-1|1.
    web->on("/radio", HTTP_ANY, [this]() {
      if (web->method() == HTTP_POST) {
        if (web->hasArg("src")) {
          if (web->arg("src") == "v") radio.toVerpixeld();
          else if (radio.url[0]) radio.play(radio.station, radio.url);
          else if (radio.favCount) radio.playFav(0);
          else radio.source = SRC_RADIO;
          radio.saveSource();
        }
        if (web->hasArg("stop")) radio.stop();
        if (web->hasArg("play") && radio.url[0]) radio.play(radio.station, radio.url);
        else if (web->hasArg("play") && radio.favCount) radio.playFav(0);
        if (web->hasArg("fav")) { radio.playFav(web->arg("fav").toInt()); radio.saveSource(); }
        if (web->hasArg("url") && !web->hasArg("add")) {
          String u = web->arg("url");
          if (u.startsWith("http")) { radio.play(web->arg("name").c_str(), u.c_str()); radio.saveSource(); }
        }
        if (web->hasArg("add")) {
          String u = web->arg("url");
          u.trim();
          if (u.startsWith("http")) radio.addFav(web->arg("name").c_str(), u.c_str());
        }
        if (web->hasArg("del")) radio.removeFav(web->arg("del").toInt());
        if (web->hasArg("move")) radio.moveFav(web->arg("move").toInt(), web->arg("d").toInt() < 0 ? -1 : 1);
        delay(30);   // the radio task picks the command up (playing, station)
      }
      web->send(200, "application/json", radioJson());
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
      if (web->hasArg("speaker")) { cfg.speaker = web->arg("speaker").toInt() != 0; save = true; }
      if (web->hasArg("bg")) { cfg.onlyBG = web->arg("bg").toInt() != 0; save = true; }
      if (web->hasArg("scmin")) { cfg.sceneMin = constrain(web->arg("scmin").toInt(), 0, 60); save = true; }
      if (web->hasArg("anim")) { cfg.anim = constrain(web->arg("anim").toInt(), 0, SceneCount); save = true; }
      if (web->hasArg("animaft")) { cfg.animAfter = constrain(web->arg("animaft").toInt(), 1, 60); save = true; }
      if (web->hasArg("night")) { cfg.nightDim = web->arg("night").toInt() != 0; save = true; }
      if (web->hasArg("bass")) { cfg.bass = constrain(web->arg("bass").toInt(), -6, 6); audio.eqDirty = true; save = true; }
      if (web->hasArg("treble")) { cfg.treble = constrain(web->arg("treble").toInt(), -6, 6); audio.eqDirty = true; save = true; }
      if (web->hasArg("bassf")) {
        int f = web->arg("bassf").toInt();
        for (int i = 0; i < BassFreqCount; i++) if (BassFreqs[i] == f) { cfg.bassHz = f; audio.eqDirty = true; save = true; }
      }
      if (web->hasArg("logos")) { cfg.logos = web->arg("logos").toInt() != 0; save = true; }
      if (web->hasArg("wxplace")) {
        String p = web->arg("wxplace");
        p.trim();
        if (p != cfg.wxPlace) { cfg.wxPlace = p; cfg.wxLat = cfg.wxLon = 0; weather.changed(); save = true; }
      }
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
      restartNow();
    });
    web->on("/reboot", HTTP_POST, [this]() { web->send(200, "text/plain", "restarting"); restartNow(); });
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
    if (radio.playing) radio.stop();         // the whole Wi-Fi for the update (it plays again after the restart)
    if (Update.isRunning()) Update.abort();   // an upload cut off by Wi-Fi left one open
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
    // The old firmware is fine (it ran the update): keep it as the fallback, the new one must prove itself.
    if (updateOk) { confirmFirmware("before update"); delay(500); ESP.restart(); }
  }

  void loop() {
    if (web) web->handleClient();
    if (keyCheckAt && (int32_t)(millis() - keyCheckAt) >= 0) {
      keyCheckAt = 0;
      if (host.state == keyCheckState) toast("verpixeld did not answer");
    }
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
        airplay.announce();
        // The time for the clock and the alarms: the router first (most answer NTP), then the pool.
        static char gw[16];
        snprintf(gw, sizeof gw, "%s", WiFi.gatewayIP().toString().c_str());
        configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", gw, "de.pool.ntp.org", "pool.ntp.org");
      }
    } else if (!g_apMode && !everConnected && now - startedAt > 30000) {
      // No connection after 30 s: offer the set-up page and keep trying.
      Serial.println("[net] no Wi-Fi after 30 s, set-up access point on as well");
      startAp(true);
      web->stop();
      delete web;
      startWeb(80);
    }

    // A weak link for a minute (below -75 dBm): look again for the strongest access point. The ESP32 does
    // not roam by itself; after a restart or a channel change it can sit on a far one.
    static uint32_t weakSince = 0, lastRoam = 0;
    if (WiFi.status() == WL_CONNECTED && !g_apMode) {
      int rssi = WiFi.RSSI();
      if (rssi < -75 && rssi != 0) {
        if (!weakSince) weakSince = now;
        if (now - weakSince > 60000 && now - lastRoam > 300000) {
          lastRoam = now;
          weakSince = 0;
          char t[48];
          snprintf(t, sizeof t, "weak (%d dBm): looking again", rssi);
          wifiNote(t);
          WiFi.disconnect(false, false);
          WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
        }
      } else {
        weakSince = 0;
      }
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

/** The wall visualizer runs on a board's spectrum (VSET flag 32): this one sends it while it plays. */
static void sendWallSpectrum() {
  if ((host.setFlags & 32) && audio.live) net.sendSpectrum(audio.bands, Bands);
}
