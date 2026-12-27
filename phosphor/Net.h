#include "esp_core_dump.h"
#include "lwip/sockets.h"
#include "lwip/tcpip.h"
#include "lwip/priv/tcp_priv.h"
// Network: Wi-Fi (station, or a set-up access point), PixTone on UDP 7779, web page and /status on 5000.
#pragma once

bool g_apMode = false;
char g_apName[40];

// Wi-Fi diagnostics: disconnects with their reason, the access point it is on and how often it changed.
static volatile uint32_t g_wifiDrops = 0, g_wifiDropReason = 0, g_wifiDropAt = 0, g_apChanges = 0;
static char g_wifiLog[6][48];
static volatile uint8_t g_wifiLogPos = 0;
static uint8_t g_lastBssid[6];

// Loss log: each stretch of trouble with verpixeld's sound (gaps, losses, under- and overruns) with the
// seconds since start it began and ended, the longest time no packet came, the signal and the internal
// heap's largest block (the Wi-Fi driver's receive buffers come from there). Answers "when, and why".
static char g_lossLog[8][112];
static uint8_t g_lossPos = 0;

// ---- Web self-check ----
// verpixeld takes port 5000 for the speaker's health: it has to answer always. Once the page went dead
// while the sound played on and ping answered (no TCP connection taken any more). A task asks the own
// page every 30 s (10 s after a miss); three misses in a row rebuild the web server. What the stack
// held at the last miss (sockets, TCP connections by state, internal heap) is kept over a restart.
RTC_NOINIT_ATTR static char g_webLast[128];
RTC_NOINIT_ATTR static uint32_t g_webLastMagic;
static volatile bool g_webRebuild = false;
static volatile uint16_t g_webFails = 0;
static volatile uint16_t g_webFixes = 0;
static volatile uint32_t g_webChecks = 0;
static uint32_t g_loopMax = 0, g_loopMaxAt = 0;   // ms the main loop stood still at most, and when (s)

struct TcpCount { int est = 0, closeWait = 0, finWait = 0, timeWait = 0, other = 0; };
struct TcpCountReq { TcpCount c; SemaphoreHandle_t done; };

static void tcpCountIn(void *arg) {   // in the TCP/IP thread: the lists are its own
  TcpCountReq *r = (TcpCountReq *)arg;
  for (struct tcp_pcb *p = tcp_active_pcbs; p; p = p->next) {
    if (p->state == ESTABLISHED) r->c.est++;
    else if (p->state == CLOSE_WAIT) r->c.closeWait++;
    else if (p->state == FIN_WAIT_1 || p->state == FIN_WAIT_2) r->c.finWait++;
    else r->c.other++;
  }
  for (struct tcp_pcb *p = tcp_tw_pcbs; p; p = p->next) r->c.timeWait++;
  xSemaphoreGive(r->done);
}

static int socketsUsed() {
  int n = 0;
  for (int fd = LWIP_SOCKET_OFFSET; fd < LWIP_SOCKET_OFFSET + CONFIG_LWIP_MAX_SOCKETS; fd++)
    if (lwip_fcntl(fd, F_GETFL, 0) >= 0) n++;
  return n;
}

/** One line: sockets in use, TCP connections by state, internal heap free and largest block. */
static void netDiag(char *out, size_t n) {
  // On the heap: should the TCP/IP thread be stuck, the callback may still come later and must find it.
  TcpCountReq *r = new TcpCountReq();
  r->done = xSemaphoreCreateBinary();
  bool queued = r->done && tcpip_callback(tcpCountIn, r) == ERR_OK;
  bool counted = queued && xSemaphoreTake(r->done, pdMS_TO_TICKS(1000)) == pdTRUE;
  TcpCount c = r->c;
  if (counted || !queued) {
    if (r->done) vSemaphoreDelete(r->done);
    delete r;
  }   // else leave it to the late callback (a few bytes, once per stuck thread)
  int len = snprintf(out, n, "sock %d/%d, ", socketsUsed(), CONFIG_LWIP_MAX_SOCKETS);
  if (counted)
    len += snprintf(out + len, n - len, "tcp est %d cw %d fw %d tw %d oth %d, ", c.est, c.closeWait, c.finWait, c.timeWait, c.other);
  else
    len += snprintf(out + len, n - len, "tcp thread silent, ");
  snprintf(out + len, n - len, "heap %u blk %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

/** Ask the own page (/ping) over 127.0.0.1: the same server, sockets and TCP connections verpixeld needs. false: why says what failed. */
static bool webProbe(char *why, size_t n) {
  int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s < 0) { snprintf(why, n, "no socket (%d)", errno); return false; }
  fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(5000);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // the own Wi-Fi address does not loop back here
  bool ok = false;
  auto wait = [&](bool forWrite, int ms) {
    fd_set f;
    FD_ZERO(&f);
    FD_SET(s, &f);
    timeval tv = {ms / 1000, (ms % 1000) * 1000};
    return select(s + 1, forWrite ? nullptr : &f, forWrite ? &f : nullptr, nullptr, &tv) > 0;
  };
  if (connect(s, (sockaddr *)&a, sizeof a) != 0 && errno != EINPROGRESS) snprintf(why, n, "connect (%d)", errno);
  else if (!wait(true, 3000)) snprintf(why, n, "no connection in 3 s");
  else {
    int err = 0;
    socklen_t el = sizeof err;
    getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el);
    static const char req[] = "GET /ping HTTP/1.0\r\n\r\n";
    char buf[16] = {};
    if (err) snprintf(why, n, "connect (%d)", err);
    else if (send(s, req, sizeof req - 1, 0) != (int)sizeof req - 1) snprintf(why, n, "send (%d)", errno);
    else if (!wait(false, 5000)) snprintf(why, n, "no answer in 5 s");
    else {
      uint32_t t0 = millis();
      int got = 0, r = 0;
      while (got < 12 && millis() - t0 < 5000) {
        r = recv(s, buf + got, sizeof buf - 1 - got, 0);
        if (r > 0) got += r;
        else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) break;
        else wait(false, 500);
      }
      if (got < 12) snprintf(why, n, "no answer (got %d, recv %d, errno %d)", got, r, r < 0 ? errno : 0);
      else if (strncmp(buf + 9, "200", 3)) snprintf(why, n, "answer %.12s", buf);
      else ok = true;
    }
  }
  close(s);
  return ok;
}

static void webCheckTask(void *) {
  bool everOk = false;
  vTaskDelay(pdMS_TO_TICKS(90000));
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(g_webFails ? 10000 : 30000));
    if (g_apMode || WiFi.status() != WL_CONNECTED) { g_webFails = 0; continue; }
    char why[40], diag[96];
    g_webChecks++;
    if (webProbe(why, sizeof why)) {
      everOk = true;
      if (g_webFails) Serial.printf("[web] answers again after %u misses\n", g_webFails);
      g_webFails = 0;
      continue;
    }
    g_webFails++;
    netDiag(diag, sizeof diag);
    snprintf(g_webLast, sizeof g_webLast, "%lu s: %s, %s", (unsigned long)(millis() / 1000), why, diag);
    g_webLastMagic = 0x57454231;
    Serial.printf("[web] own page did not answer (%u): %s\n", g_webFails, g_webLast);
    // A new server (new listening socket) after three misses in a row, again every six. Never a restart: with Wi-Fi
    // losing packets the page can be slow while the sound still plays, and a restart would cut the sound.
    if (g_webFails % 6 == 3 && everOk) g_webRebuild = true;
  }
}

/**
 * The core's WebServer, with a connection check that works. NetworkClient::connected() asks recv(fd, .., 0) and then
 * reads errno, which that call leaves alone. A stale ECONNRESET from anything else in this task dropped every fresh
 * connection unread (the caller got a reset); errno cleared instead kept connections the caller had given up on, five
 * seconds each, and the page fell behind. So errno is set from the connection itself: a peek that finds it closed by
 * the other side says ENOTCONN, a real error stays, anything else (data or nothing yet) says EWOULDBLOCK.
 */
class SafeWebServer : public WebServer {
public:
  using WebServer::WebServer;
  void handle() {
    errno = EWOULDBLOCK;
    int fd = _currentStatus != HC_NONE ? _currentClient.fd() : -1;
    if (fd >= 0) {
      char c;
      int r = recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
      if (r == 0) errno = ENOTCONN;
      else if (r > 0 || errno == EAGAIN) errno = EWOULDBLOCK;
      // One connection at a time, four waiting: the core waits 5 s for a request that does not come. With Wi-Fi
      // losing packets that filled the queue and the page stopped taking connections. 2 s, then the next one.
      if (r < 0 && errno == EWOULDBLOCK && _currentStatus == HC_WAIT_READ && millis() - _statusChange > 2000) _currentClient.stop();
    }
    // Phosphor sends no server-sent events: a connection held after its answer is the bug below, let it go.
    if (_currentStatus == HC_WAIT_CLOSE) _currentClient.stop();   // connected() is false then, the server moves on
    bool idle = _currentStatus == HC_NONE;
    handleClient();
    if (idle && _currentStatus != HC_NONE) {
      accepted++;
      // Core 3.0.4: NetworkClient(int fd), the one accept() uses, leaves _sse uninitialised. Where it happened to be
      // true, the server kept the connection open after the answer as an event stream, for as long as the caller
      // kept it (verpixeld, browsers): no other connection was taken, and the page was dead while the sound played.
      _currentClient.setSSE(false);
    }
  }
  uint32_t accepted = 0;   // connections taken, for the diagnosis
  /** Where the server stands: state (0 idle, 1 waiting for the request, 2 waiting for the close), since when, fd. */
  void describe(char *out, size_t n) {
    snprintf(out, n, "web state %d for %lu ms, fd %d, taken %lu", (int)_currentStatus,
             (unsigned long)(millis() - _statusChange), _currentClient.fd(), (unsigned long)accepted);
  }
};

static void wifiNote(const char *text) {
  uint8_t i = g_wifiLogPos++ % 6;
  snprintf(g_wifiLog[i], sizeof g_wifiLog[i], "%lu s %s", (unsigned long)(millis() / 1000), text);
  Serial.printf("[wifi] %s\n", text);
}

static const uint32_t MagicPton = 0x4E4F5450, MagicVol = 0x4C4F5656, MagicTitle = 0x54495456;
static const uint32_t MagicClock = 0x4B4C4356, MagicPlay = 0x594C5056, MagicSet = 0x54455356;
static const uint32_t MagicKey = 0x59454B56, MagicList = 0x54534C56, MagicListLong = 0x58534C56;
static const uint32_t MagicSpc = 0x43505356, MagicAlert = 0x524C4156;

static const char PageHtml[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Phosphor</title>
<style>body{font:15px system-ui,sans-serif;background:#111;color:#ddd;margin:0;padding:16px;max-width:560px}
h1{font-size:20px;margin:0 0 12px}fieldset{border:1px solid #333;border-radius:8px;margin:0 0 14px;padding:10px 12px}
legend{color:#8ab}label{display:flex;justify-content:space-between;align-items:center;gap:10px;margin:6px 0}
input,select,button{font:inherit;background:#222;color:#ddd;border:1px solid #444;border-radius:6px;padding:5px 8px}
input[type=range]{flex:1}button{cursor:pointer}.k{color:#888}.it{display:flex;align-items:center;gap:10px;padding:5px 0;border-top:1px solid #222;color:inherit;text-decoration:none}a.it:hover{background:#1a1a1a}
.it img,.ph{width:44px;height:44px;border-radius:4px;background:#222;flex:none;object-fit:cover}.ph{display:flex;align-items:center;justify-content:center;color:#678;font-size:20px}.r{border-radius:50%!important}
.tx{flex:1;min-width:0}.tx div{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.tabs{display:flex;gap:6px;margin:10px 0 6px}.tabs button{flex:1}.tabs .on{background:#246;border-color:#48a;color:#fff}
#st{white-space:pre-wrap;font:13px monospace;color:#9c9}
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
<fieldset><legend>Music (DLNA, podcasts, Tidal)</legend>
<div id="mnow" class="k">...</div>
<label>Track <span><button onclick="mc({op:'prev'})">&#9664;&#9664;</button> <button onclick="mc({op:'pause'})">&#9654; / &#10074;&#10074;</button> <button onclick="mc({op:'next'})">&#9654;&#9654;</button></span></label>
<label>Seek <span><button onclick="mc({op:'seek',d:-60})">-1 min</button> <button onclick="mc({op:'seek',d:-10})">-10 s</button> <button onclick="mc({op:'seek',d:10})">+10 s</button> <button onclick="mc({op:'seek',d:60})">+1 min</button></span></label>
<label>Shuffle <input type="checkbox" id="mshuf" onchange="mc({op:'shuffle',on:this.checked?1:0})"></label>
<label>Search <input id="mq" placeholder="artist, album or title" style="flex:1" onkeydown="if(event.key=='Enter')mfind(tdOn&&(!mReady||inTd)?'tidal':'server')"><button id="mfs" onclick="mfind('server')">On the server</button> <button id="mft" onclick="mfind('tidal')">On Tidal</button></label>
<div id="mlist"></div>
<label>Server <span id="msrv" class="k" style="flex:1;margin-left:8px"></span><button onclick="mc({op:'search'})">Search</button></label>
<label>Address <input id="maddr" placeholder="192.168.1.5:8200" style="flex:1"><button onclick="mc({op:'addr',a:$('maddr').value})">Use</button></label>
<div id="msrvs"></div>
<label>Podcasts <span><button onclick="mc({op:'pods'})">Open</button></span></label>
<div id="mpods"></div>
<label>Feed <input id="mfeed" placeholder="https://.../feed.xml (RSS)" style="flex:1"><button onclick="mc({op:'padd',u:$('mfeed').value});$('mfeed').value=''">Add</button></label></fieldset>
<fieldset><legend>Tidal (experimental)</legend><div id="td" class="k">...</div><div id="tdb"></div>
<label>FLAC if Tidal gives it (off = AAC 320) <input type="checkbox" id="tdq" onchange="mc({op:'tq',on:this.checked?1:0})"></label>
<details><summary class="k">Client ID</summary>
<label>ID <input id="tdid" autocomplete="off" style="flex:1"></label><label>Secret <input id="tdsec" type="password" autocomplete="new-password" style="flex:1"></label>
<label><span class="k">Unofficial: Tidal's terms do not allow it, and it may stop working any day. Saving logs out. Both empty: forget everything.</span><button onclick="mc({op:'tcred',id:$('tdid').value,sec:$('tdsec').value});$('tdid').value=$('tdsec').value=''">Save</button></label></details></fieldset>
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
<label>Holiday animations by themselves (24 and 31 December) <input type="checkbox" id="festive"></label>
<label>Darker at night (22-7 h) <input type="checkbox" id="night"></label>
<label>Station logos on Now playing (radio) <input type="checkbox" id="logos"></label>
<label>Weather for (town, empty = none) <input id="wxplace" placeholder="e.g. Hamburg"></label>
<div id="wx" class="k"></div></fieldset>
<fieldset><legend>Songs played</legend><div id="songs" class="k">...</div></fieldset>
<fieldset><legend>Rotary encoder</legend>
<label>Steps per detent <select id="encs"><option>1</option><option>2</option><option>4</option></select></label>
<label>Reverse <input type="checkbox" id="encr"></label></fieldset>
<fieldset><legend>Wi-Fi</legend><div id="nets" class="k">...</div>
<label>Network <input id="ssid" list="ssids" maxlength="32" style="flex:1"><datalist id="ssids"></datalist>
<button onclick="scan()">Scan</button></label><div id="scanned"></div>
<label>Password <input type="password" id="pass" maxlength="64" autocomplete="new-password" style="flex:1"></label>
<button onclick="wifi(0)">Connect and restart</button> <button onclick="wifi(1)">Only remember</button>
<div id="sgn" class="k"></div></fieldset>
<fieldset id="batf" hidden><legend>Battery</legend><label>Level <span id="bat"></span></label>
<label>Calibrate: volts measured at the cell <span><input id="batv" inputmode="decimal" placeholder="4.06" style="width:70px"> <button onclick="set('batv',$('batv').value)">Use</button></span></label>
<label>Power off <button onclick="if(confirm('Switch off? Only the button on the back switches it on again.'))fetch('/off',{method:'POST'})">Off</button></label></fieldset>
<fieldset><legend>System</legend><label>Name <input id="name" placeholder="phosphor-xxxx"></label>
<label>Firmware <input type="file" id="fw" accept=".bin"><button onclick="upd()">Update</button></label>
<button onclick="fetch('/reboot',{method:'POST'})">Restart</button> <span class="k" id="msg"></span></fieldset>
<script>
const $=id=>document.getElementById(id);let busy=false,first=true;
function show(s){$('h').textContent=s.host;$('st').textContent=
`${s.ip}  ${s.ssid} ${s.rssi} dBm  ch ${s.channel}  AP ${s.bssid}  up ${s.up} s  ${s.ver}\n`+
`Wi-Fi drops ${s.drops} (last reason ${s.dropReason}, ${s.dropAgo} s ago)  AP changes ${s.apChanges}  heap ${s.heap} (min ${s.heapMin})\n`+
`${(s.wifiLog||[]).join('  |  ')}\n`+((s.lossLog||[]).length?`trouble: ${s.lossLog.join('\n         ')}\n`:'')+`${s.live?'playing':'idle'}  fill ${s.fillMs} ms  target ${s.lat} ms\n`+
`underruns ${s.underrun}  overruns ${s.overrun}  lost ${s.lost}  packets ${s.packets}\n`+
`gaps ${s.holes}  filled by copies ${s.filled}  copies ${s.dups}  late ${s.late}\n${s.title||''}`+(s.pics?`\npictures: ${s.pics}`:'');
if(s.wx)$('wx').textContent=s.wx.err?s.wx.err:s.wx.valid?`${s.wx.found}: ${s.wx.temp} °C, code ${s.wx.code}`:(s.wx.place?'asking ...':'');
const b=s.bat;$('batf').hidden=!(b&&b.ok);if(b&&b.ok)$('bat').textContent=`${b.pct} %, ${b.v.toFixed(2)} V, ${b.plug?'charger plugged in':'on battery'}`;
$('vv').textContent=s.vol;if(first||document.activeElement!==$('vol'))$('vol').value=s.vol;
if(first){$('mute').checked=!!s.mute;$('cush').value=s.cush;$('vfd').checked=!!s.vfd;$('vfdb').value=s.vfdb;
$('vfdk').value=s.vfdk;$('encs').value=s.encs;$('encr').checked=!!s.encr;$('name').value=s.name;$('stereo').checked=!!s.stereo;$('speaker').checked=!!s.speaker;$('bg').checked=!!s.bg;$('dupms').value=s.dupms;$('bass').value=s.bass;$('bassf').value=s.bassf;$('treble').value=s.treble;
const vs=s.views||[];$('view').innerHTML=vs.slice(0,7).map((n,i)=>`<option value="${i}">${n}</option>`).join('');$('view').value=s.view;$('anim').innerHTML='<option value="0">off</option>'+vs.slice(7).map((n,i)=>`<option value="${i+1}">${n}</option>`).join('');$('anim').value=s.anim;$('animaft').value=s.animaft;$('scmin').value=s.scmin;$('night').checked=!!s.night;$('festive').checked=!!s.festive;$('logos').checked=!!s.logos;$('wxplace').value=s.wx?s.wx.place:'';
if(!$('ssid').options.length){const o=document.createElement('option');o.textContent=s.ssid||'';$('ssid').appendChild(o)}first=false}}
function poll(){if(!busy)fetch('/status').then(r=>r.json()).then(show).catch(()=>{})}
function set(k,v){fetch('/set?'+k+'='+encodeURIComponent(v),{method:'POST'}).then(r=>r.json()).then(show)}
$('vol').oninput=e=>set('vol',e.target.value);$('mute').onchange=e=>set('mute',e.target.checked?1:0);
for(const k of['cush','vfdb','vfdk','encs','name','dupms','scmin','anim','animaft','wxplace','bass','bassf','treble'])$(k).onchange=e=>set(k,e.target.value);
$('view').onchange=e=>fetch('/view?n='+e.target.value,{method:'POST'});
for(const k of['vfd','encr','stereo','speaker','bg','night','festive','logos'])$(k).onchange=e=>set(k,e.target.checked?1:0);
function scan(){$('scanned').textContent='scanning...';fetch('/scan').then(r=>r.json()).then(l=>{$('ssids').innerHTML='';$('scanned').innerHTML='';
const seen={};for(const n of l.sort((a,b)=>b.rssi-a.rssi)){if(!n.ssid||seen[n.ssid])continue;seen[n.ssid]=1;
const o=document.createElement('option');o.value=n.ssid;$('ssids').appendChild(o);
const b=document.createElement('button');b.textContent=`${n.ssid} (${n.rssi} dBm${n.lock?'':', open'})`;b.onclick=()=>{$('ssid').value=n.ssid;$('pass').focus()};
$('scanned').appendChild(b);$('scanned').append(' ')}}).catch(()=>$('scanned').textContent='no answer, try again')}
function wifi(k){const b=new URLSearchParams({ssid:$('ssid').value,pass:$('pass').value});if(k)b.append('keep',1);
fetch('/wifi',{method:'POST',body:b}).then(r=>r.text()).then(t=>{$('scanned').textContent=t;$('pass').value='';npoll()})}
function nc(o){fetch('/nets',{method:'POST',body:new URLSearchParams(o)}).then(r=>r.json()).then(nshow)}
function nshow(d){$('nets').innerHTML=d.nets.map((n,i)=>`<label><span style="color:#ddd">${esc(n.ssid)} <span class="k">${n.ssid==d.now?'connected':''}${n.lock?'':' open'}${n.page?' sign-in page':''}</span></span><span>`+
(i?`<button onclick="nc({first:${i}})">First</button> `:'')+(d.nets.length>1?`<button onclick="nc({del:${i}})">Remove</button>`:'')+`</span></label>`).join('')||'none yet';
$('sgn').innerHTML=d.signin?`Sign-in: join <b>${esc(d.ap)}</b> with a phone (password on the display) and accept the network's page. ${d.phones} connected. <button onclick="nc({signin:0})">Close</button>`
:d.now?(d.internet==2?'This network wants a sign-in. ':'')+`<button onclick="nc({signin:1})">Sign-in page by phone</button>`:''}
function npoll(){if(!busy)fetch('/nets').then(r=>r.json()).then(nshow).catch(()=>{})}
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
function fmt(s){return Math.floor(s/60)+':'+String(s%60).padStart(2,'0')}
let tdOn=0,mReady=0,inTd=0;
function mfind(w){if($('mq').value.trim().length>1)mc({op:'find',q:$('mq').value,in:w})}
let ml=[],mgen=0,mq='',mlh='';
function mtab(k){mc({op:'find',q:mq,in:inTd?'tidal':'server',k:k})}
function mrow(e,i,on){const p=/^https?:\/\//.test(e.p||'')?`<img class="${e.k}" src="${esc(e.p)}" loading="lazy" referrerpolicy="no-referrer" alt="" onerror="this.style.visibility='hidden'">`
:`<span class="ph ${e.k}">${e.k=='r'||!e.f?'&#9834;':e.k=='a'?'&#9678;':'&#128193;'}</span>`;
const t=`${p}<div class="tx"><div>${on?'&#9654; ':''}${esc(e.t)}</div>${e.a?`<div class="k">${esc(e.a)}${e.b?' &middot; '+esc(e.b):''}</div>`:''}</div>`;
return e.f?`<a href="#" class="it" onclick="mc({op:'open',i:${i}});return false">${t}<span class="k">&#8250;</span></a>`
:`<div class="it">${t}<span class="k">${e.d?fmt(e.d):''}</span><button onclick="mc({op:'play',i:${i}})">&#9654;</button></div>`}
function mshow(m){if(m.list){ml=m.list;mgen=m.gen}else m.list=ml;mq=m.q;
tdOn=m.tidal.st==3;mReady=m.ready;inTd=m.td;$('mfs').style.display=mReady?'':'none';$('mft').style.display=tdOn?'':'none';
$('mnow').textContent=m.now?`${m.playing?(m.paused?'paused':'playing'):'stopped'}: ${m.now}${m.dur?'  '+fmt(m.pos)+' / '+fmt(m.dur):''}`:'nothing plays';
$('msrv').textContent=m.server||'none chosen';$('mshuf').checked=!!m.shuffle;
$('msrvs').innerHTML=(m.searching?'<div class="k">searching ...</div>':'')+(m.ready?'':m.servers.map((s,i)=>`<label><span>${esc(s)}</span><button onclick="mc({op:'server',i:${i}})">Use</button></label>`).join(''))+(m.error?`<div class="k">${esc(m.error)}</div>`:'');
$('mpods').innerHTML=(m.adding?'<div class="k">adding the podcast ...</div>':'')+m.pods.map((p,i)=>`<label><span>${esc(p)}</span><button onclick="if(confirm('Remove this podcast?'))mc({op:'pdel',i:${i}})">Remove</button></label>`).join('');
tshow(m.tidal);
if(!m.ready&&!m.pod){$('mlist').innerHTML=mlh='';return}
let h=`<div class="k">${m.path.map(esc).join(' / ')}</div>`;
if(m.depth)h+=`<label><span><button onclick="mc({op:'up'})">&#8592; up</button> <button onclick="mc({op:'home'})">top</button></span></label>`;
if(m.find)h+=`<div class="tabs">${[['r','Artists'],['a','Albums'],['t','Tracks']].map(x=>`<button class="${m.find==x[0]?'on':''}" onclick="mtab('${x[0]}')">${x[1]}</button>`).join('')}</div>`;
if(m.loading)h+='<div class="k">loading ...</div>';else{
if(m.tracks)h+=`<label><span><button onclick="mc({op:'all'})">Play all</button> <button onclick="mc({op:'all',sh:1})">Shuffle all</button></span></label>`;
if(m.find&&m.list.length)h+=`<div class="k">${m.total} on ${m.td?'Tidal':esc(m.server)}</div>`;
m.list.forEach((e,i)=>h+=mrow(e,i,i==m.on));
if(m.start>0||m.start+m.list.length<m.total)h+=`<label><span class="k">${m.start+1}-${m.start+m.list.length} of ${m.total}</span><span>`+
(m.start>0?`<button onclick="mc({op:'page',d:-1})">&#8592;</button> `:'')+(m.start+m.list.length<m.total?`<button onclick="mc({op:'page',d:1})">&#8594;</button>`:'')+'</span></label>';
const on=m.td?'Tidal':esc(m.server);if(!m.list.length)h+=m.find?`<label><span class="k">nothing found on ${on}</span>${m.td?(mReady?`<button onclick="mfind('server')">Try the server</button>`:''):(tdOn?`<button onclick="mfind('tidal')">Try Tidal</button>`:'')}</label>`:'<div class="k">empty</div>'}
if(h!=mlh)$('mlist').innerHTML=mlh=h}
let tdh='';
function tshow(t){$('td').textContent=(t.busy?'asking Tidal ...':t.st==0?'no client ID yet':t.st==1?'not logged in':t.st==2?`Open the link, log in at Tidal and allow the device. Code ${t.code}, ${t.left} s left.`:'connected'+(t.fmt?', last track: '+t.fmt:''))+(t.err?'  -  '+t.err:'');
$('tdq').checked=!!t.flac;
const h=t.st==1&&!t.busy?`<label><span></span><button onclick="mc({op:'tlogin'})">Log in</button></label>`:t.st==2&&t.link.startsWith('https://link.tidal.com')?`<label><a target="_blank" rel="noopener noreferrer" style="color:#9cf" href="${encodeURI(t.link)}">${esc(t.link)}</a><button onclick="mc({op:'tlogout'})">Cancel</button></label>`:t.st==3?`<label><span><button onclick="mc({op:'tidal'})">Open</button></span><button onclick="if(confirm('Log out of Tidal?'))mc({op:'tlogout'})">Log out</button></label>`:'';
if(h!=tdh)$('tdb').innerHTML=tdh=h}
function mpoll(){if(!busy)fetch('/music?g='+mgen).then(r=>r.json()).then(mshow).catch(()=>{})}
function mc(o){fetch('/music',{method:'POST',body:new URLSearchParams(o)}).then(r=>r.json()).then(mshow)}
const DAYS=['every day','Mon-Fri','Sat-Sun','once'];let aEdit=false;
function ashow(a){$('slp').textContent=(a.sleep?a.sleep+' min left':'off')+(a.standby?'  (standby)':'')+(a.ringing?'  RINGING':'');
if(aEdit)return;let h='';a.alarms.forEach((x,i)=>{const t=String(Math.floor(x.min/60)).padStart(2,'0')+':'+String(x.min%60).padStart(2,'0');
let st=`<option value="-1">last station</option><option value="-3">music (the folder played last)</option><option value="-2">beep</option>`+a.favs.map((f,j)=>`<option value="${j}">${esc(f)}</option>`).join('');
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
hpoll();setInterval(hpoll,10000);npoll();setInterval(npoll,5000);
apoll();setInterval(apoll,3000);
rpoll();setInterval(rpoll,2000);
mpoll();setInterval(mpoll,2000);
poll();setInterval(poll,1000);
</script></body></html>)HTML";

struct Net {
  AsyncUDP udp;
  SafeWebServer *web = nullptr;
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
    wlan.load();
    wlan.begin();
    wlan.setup = forceSetup;
    if (forceSetup || !wlan.count) startAp(false);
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
      // Several networks: Wlan::seek() looks which one is there (from loop()).
      cfg.ssid = wlan.nets[0].ssid;
      cfg.pass = wlan.nets[0].pass;
      if (wlan.count == 1) Wlan::join(cfg.ssid.c_str(), cfg.pass.c_str());
    }
    udp.listen(7779);
    udp.onPacket([this](AsyncUDPPacket &p) { onPacket(p); });
    startWeb(g_apMode ? 80 : 5000);
    xTaskCreatePinnedToCore(webCheckTask, "webchk", 4096, nullptr, 1, nullptr, 0);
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
      case MagicAlert:
        smoke.take(d, n);
        return;   // comes even when no wall runs: no sign of one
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
    if (!peerPort && !ctlPort) return;
    uint8_t b[12];
    uint16_t fill = (uint16_t)min<uint32_t>(audio.w - audio.r, 65535);
    uint16_t und = (uint16_t)audio.underruns, ovr = (uint16_t)audio.overruns;
    uint16_t flags = (audio.live ? 1 : 0) | (WiFi.status() == WL_CONNECTED ? 2 : 0) | (effectiveMute() ? 4 : 0);
    memcpy(b, &MagicPton, 4);
    memcpy(b + 4, &fill, 2);
    memcpy(b + 6, &und, 2);
    memcpy(b + 8, &ovr, 2);
    memcpy(b + 10, &flags, 2);
    if (peerPort) udp.writeTo(b, sizeof b, peerIp, peerPort);
    // VALV once a second to verpixeld's control socket, which it reads: "here", even while /status is slow over
    // Wi-Fi (one connection at a time, lost packets). verpixeld shows the board online on either. Uptime in s.
    uint32_t now = millis();
    if (ctlPort && now - aliveAt >= 1000) {
      aliveAt = now;
      uint32_t up = now / 1000;
      uint8_t a[8] = {'V', 'A', 'L', 'V', (uint8_t)up, (uint8_t)(up >> 8), (uint8_t)(up >> 16), (uint8_t)(up >> 24)};
      udp.writeTo(a, sizeof a, ctlIp, ctlPort);
    }
  }
  uint32_t aliveAt = 0;

  // ---- web ----

  static void jsonEscape(String &out, const char *s) {
    for (; *s; s++) {
      char c = *s;
      if (c == '"' || c == '\\') { out += '\\'; out += c; }
      else if ((uint8_t)c < 0x20) out += ' ';
      else out += c;
    }
  }

  /** known: the list the page already has (its "gen"): then not once more. */
  String musicJson(uint32_t known = 0) {
    String j = "{\"ready\":" + String(music.ready() ? 1 : 0) + ",\"server\":\"";
    jsonEscape(j, music.serverName);
    j += "\",\"searching\":" + String(music.searching ? 1 : 0) + ",\"error\":\"";
    jsonEscape(j, music.error);
    j += "\",\"servers\":[";
    for (int i = 0; i < music.foundCount; i++) { if (i) j += ','; j += '"'; jsonEscape(j, music.found[i].name); j += '"'; }
    j += "],\"path\":[";
    for (int i = 0; i < music.depth; i++) { j += '"'; jsonEscape(j, music.path[i].title); j += "\","; }
    j += '"'; jsonEscape(j, music.listTitle); j += '"';
    j += "],\"depth\":" + String(music.depth) + ",\"loading\":" + String(music.loading ? 1 : 0);
    j += ",\"start\":" + String(music.start) + ",\"total\":" + String(music.total);
    j += ",\"shuffle\":" + String(music.shuffle ? 1 : 0) + ",\"pod\":" + String(music.inPods() ? 1 : 0) +
         ",\"td\":" + String(music.inTidal() ? 1 : 0);
    // A search: what for (r artists, a albums, t tracks) and the words.
    bool sr = Music::isSearch(music.listId);
    j += ",\"find\":\"";
    if (sr) j += Music::searchKind(music.listId);
    j += "\",\"q\":\"";
    if (sr) jsonEscape(j, Music::searchWords(music.listId));
    j += "\"";
    j += ",\"adding\":" + String(music.feedAdding ? 1 : 0) + ",\"pods\":[";
    for (int i = 0; i < music.feedCount; i++) { if (i) j += ','; j += '"'; jsonEscape(j, music.feeds[i].name); j += '"'; }
    // Never the client ID, its secret or a token: the page has no password.
    j += "],\"tidal\":{\"st\":" + String(tidal.state) + ",\"busy\":" + String(tidal.busy ? 1 : 0);
    j += ",\"flac\":" + String(tidal.lossless ? 1 : 0) + ",\"left\":" + String(tidal.codeLeft());
    j += ",\"code\":\""; jsonEscape(j, tidal.userCode);
    j += "\",\"link\":\""; jsonEscape(j, tidal.link);
    j += "\",\"asked\":" + String(tidal.netAsked) + ",\"fails\":" + String(tidal.netFails) + ",\"net\":\""; jsonEscape(j, tidal.net);
    j += "\",\"fmt\":\""; jsonEscape(j, tidal.lastFormat);
    j += "\",\"err\":\""; jsonEscape(j, tidal.error);
    j += "\"}";
    bool tracks = false;
    int on = -1;
    if (music.lock) xSemaphoreTake(music.lock, portMAX_DELAY);
    bool whole = !known || known != music.listGen;
    if (whole) j += ",\"gen\":" + String(music.listGen) + ",\"list\":[";
    for (int i = 0; i < music.count; i++) {
      const MEntry &e = music.list[i];
      if (!e.folder) {
        tracks = true;
        if (radio.music && radio.playing && !strcmp(e.url, radio.url)) on = i;
      }
      if (!whole) continue;
      if (i) j += ',';
      j += "{\"t\":\""; jsonEscape(j, e.title);
      j += "\",\"f\":" + String(e.folder ? 1 : 0);
      j += ",\"k\":\"";
      if (e.kind) j += e.kind;
      j += "\",\"a\":\""; jsonEscape(j, e.artist);
      j += "\",\"b\":\""; jsonEscape(j, e.album);
      j += "\",\"p\":\""; jsonEscape(j, e.art);
      j += "\"";
      if (!e.folder) j += ",\"d\":" + String(e.durS);
      j += '}';
    }
    if (music.lock) xSemaphoreGive(music.lock);
    if (whole) j += "]";
    j += ",\"on\":" + String(on) + ",\"tracks\":" + String(tracks ? 1 : 0) + ",\"now\":\"";
    if (radio.music && radio.source == SRC_RADIO) jsonEscape(j, radio.streamTitle);
    j += "\",\"playing\":" + String(radio.music && radio.playing ? 1 : 0) + ",\"paused\":" + String(radio.paused ? 1 : 0);
    j += ",\"pos\":" + String(radio.position()) + ",\"dur\":" + String(radio.music ? radio.durS : 0) + "}";
    return j;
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
    j += ",\"derr\":" + String(radio.decErrors) + ",\"again\":" + String(Radio::reopened());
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
    j += ",\"gain\":" + String(audio.gainQ15) + ",\"amp\":" + String(audio.ampOn ? 1 : 0);
    if (power.fitted) {
      j += ",\"bat\":{\"ok\":" + String(power.valid ? 1 : 0) + ",\"v\":" + String((float)power.volts, 3) + ",\"pin\":" + String((float)power.pinMv, 0);
      j += ",\"pct\":" + String((int)power.pct) + ",\"plug\":" + String(power.plugged ? 1 : 0) + ",\"probe\":[" + String(power.probeOpen, 0) + "," + String(power.probeLoaded, 0) + "],\"unplugs\":" + String((uint32_t)g_unplugs) + "}";
    } else if (PIN_BAT >= 0) {   // what the search for the divider saw
      j += ",\"batPin\":[" + String(power.probeOpen, 0) + "," + String(power.probeLoaded, 0) + "," + String(digitalRead(PIN_VIN)) + "]";
    }
    j += ",\"smoke\":" + String(smoke.active() ? 1 : 0);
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
    j += "],\"lossLog\":[";
    for (int i = 0; i < 8; i++) {
      const char *l = g_lossLog[(g_lossPos + 1 + i) % 8];
      if (!l[0]) continue;
      if (j.endsWith("\"")) j += ',';
      j += '"'; jsonEscape(j, l); j += '"';
    }
    j += "],\"webChecks\":" + String(g_webChecks) + ",\"webFails\":" + String(g_webFails)
       + ",\"webFixes\":" + String(g_webFixes) + ",\"loopMax\":" + String(g_loopMax)
       + ",\"loopMaxAt\":" + String(g_loopMaxAt) + ",\"webLast\":\"";
    if (g_webLastMagic == 0x57454231) { g_webLast[sizeof g_webLast - 1] = 0; jsonEscape(j, g_webLast); }
    char nd[96];
    netDiag(nd, sizeof nd);
    j += "\",\"net\":\""; jsonEscape(j, nd);
    j += "\",\"blk\":" + String(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    j += "";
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
    j += ",\"view\":" + String(cfg.view) + ",\"scmin\":" + String(cfg.sceneMin) + ",\"anim\":" + String(cfg.anim) + ",\"animaft\":" + String(cfg.animAfter) + ",\"night\":" + String(cfg.nightDim ? 1 : 0) + ",\"festive\":" + String(cfg.festive ? 1 : 0) + ",\"logos\":" + String(cfg.logos ? 1 : 0)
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
    web = new SafeWebServer(port);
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
    // The last crash as the core dump in flash keeps it: task, PC, backtrace (decode with the build's ELF).
    web->on("/coredump", HTTP_GET, [this]() {
      esp_core_dump_summary_t *cs = (esp_core_dump_summary_t *)malloc(sizeof(esp_core_dump_summary_t));
      String j;
      if (!cs) j = "no memory";
      else if (esp_core_dump_get_summary(cs) != ESP_OK) j = "no core dump";
      else {
        char t[96];
        snprintf(t, sizeof t, "task %s pc 0x%08lx cause %lu vaddr 0x%08lx depth %lu%s\nbt", cs->exc_task,
                 (unsigned long)cs->exc_pc, (unsigned long)cs->ex_info.exc_cause, (unsigned long)cs->ex_info.exc_vaddr,
                 (unsigned long)cs->exc_bt_info.depth, cs->exc_bt_info.corrupted ? " corrupted" : "");
        j = t;
        for (uint32_t i = 0; i < cs->exc_bt_info.depth && i < 16; i++) {
          snprintf(t, sizeof t, " 0x%08lx", (unsigned long)cs->exc_bt_info.bt[i]);
          j += t;
        }
        j += "\nelf ";
        snprintf(t, sizeof t, "%.16s", (const char *)cs->app_elf_sha256);   // kept as text: the ELF's sha256
        j += t;
      }
      free(cs);
      web->send(200, "text/plain", j);
    });
    web->on("/ping", HTTP_GET, [this]() { web->send(200, "text/plain", "ok"); });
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
    // Switch the view without the encoder (also from a browser): /view?n=0..14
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
      // &left=<s>: New Year as if midnight were that many seconds away, up to 20 s after it (to see the countdown)
      int left = web->hasArg("left") ? constrain(web->arg("left").toInt(), 1, 90) : 0;
      g_previewMidnight = left ? (millis() + left * 1000) | 1 : 0;
      g_previewUntil = millis() + (left ? left * 1000 + 20000 : 10000);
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
          if (web->hasArg("station")) a.station = constrain(web->arg("station").toInt(), -3, radio.favCount - 1);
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
    web->on("/music", HTTP_ANY, [this]() {
      if (web->method() == HTTP_POST) {
        String op = web->arg("op");
        int i = web->arg("i").toInt();
        if (op == "search") { music.forget(); music.search(); }
        else if (op == "addr") music.address(web->arg("a").c_str());
        else if (op == "server") music.chooseServer(i);
        else if (op == "home") music.home();
        else if (op == "open") music.open(i, 0);
        else if (op == "up") music.up();
        else if (op == "page") music.page(web->arg("d").toInt() < 0 ? -1 : 1);
        else if (op == "play" && !airplay.active) music.play(i);
        else if (op == "all" && !airplay.active) music.playAll(web->arg("sh").toInt() != 0);
        else if (op == "next") music.next();
        else if (op == "prev") music.prev();
        else if (op == "pause") { if (radio.music && radio.playing) radio.pause(); else if (music.hasNow) music.again(); }
        else if (op == "shuffle") music.setShuffle(web->arg("on").toInt() != 0);
        else if (op == "find") { String w = web->arg("q"); w.trim(); w.toLowerCase(); if (w.length() >= 2) music.find(w.substring(0, 40).c_str(), web->arg("in") == "tidal" ? Music::W_TIDAL : web->arg("in") == "server" ? Music::W_SERVER : Music::W_HERE, web->arg("k")[0]); }
        else if (op == "seek" && radio.music && radio.playing) radio.seek((uint32_t)max<int32_t>(0, (int32_t)radio.position() + web->arg("d").toInt()));
        else if (op == "pods") music.openPods(0);
        else if (op == "padd") music.addFeed(web->arg("u").c_str());
        else if (op == "pdel") music.removeFeed(i);
        else if (op == "tidal") { if (tidal.linked()) music.openTidal(0); }
        else if (op == "tlogin") { if (!tidal.busy) { tidal.busy = true; music.send(Music::M_TLOGIN); } }
        else if (op == "tlogout") music.send(Music::M_TLOGOUT);
        else if (op == "tq") tidal.setLossless(web->arg("on").toInt() != 0);
        else if (op == "tcred") {
          snprintf(tidal.newId, sizeof tidal.newId, "%s", web->arg("id").c_str());
          snprintf(tidal.newSecret, sizeof tidal.newSecret, "%s", web->arg("sec").c_str());
          music.send(Music::M_TCRED);
        }
        delay(40);   // the music task picks it up (loading, searching)
      }
      web->send(200, "application/json", musicJson(web->method() == HTTP_GET ? strtoul(web->arg("g").c_str(), nullptr, 10) : 0));
    });
    web->on("/radio", HTTP_ANY, [this]() {
      if (web->method() == HTTP_POST) {
        if (web->hasArg("src")) {
          if (web->arg("src") == "v") radio.toVerpixeld();
          else if (radio.music && music.hasNow) music.again();   // a track: on where it stopped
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
      if (web->hasArg("festive")) { cfg.festive = web->arg("festive").toInt() != 0; save = true; }
      if (web->hasArg("night")) { cfg.nightDim = web->arg("night").toInt() != 0; save = true; }
      if (web->hasArg("bass")) { cfg.bass = constrain(web->arg("bass").toInt(), -6, 6); audio.eqDirty = true; save = true; }
      if (web->hasArg("treble")) { cfg.treble = constrain(web->arg("treble").toInt(), -6, 6); audio.eqDirty = true; save = true; }
      if (web->hasArg("bassf")) {
        int f = web->arg("bassf").toInt();
        for (int i = 0; i < BassFreqCount; i++) if (BassFreqs[i] == f) { cfg.bassHz = f; audio.eqDirty = true; save = true; }
      }
      if (web->hasArg("logos")) { cfg.logos = web->arg("logos").toInt() != 0; save = true; }
      if (web->hasArg("batv")) {   // the voltage measured at the cell: calibrates the divider
        String b = web->arg("batv");
        b.replace(',', '.');
        if (power.calibrate(b.toFloat())) save = true;
      }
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
      // ssid=&pass= (restart, unless keep=1: only remembered, after the others).
      String n = web->arg("ssid"), pw = web->arg("pass");
      bool keep = web->hasArg("keep");
      int i = wlan.find(n.c_str());
      if (!pw.length() && i >= 0) pw = wlan.nets[i].pass;   // known: its password stays
      if (!n.length() || n.length() > 32 || pw.length() > 64 || (pw.length() && pw.length() < 8)) {
        web->send(400, "text/plain", "a name of up to 32 signs, a password of 8 to 64 (or none)");
        return;
      }
      wlan.add(n.c_str(), pw.c_str(), !keep);
      if (keep) { web->send(200, "text/plain", "remembered"); return; }
      cfg.ssid = n;
      cfg.pass = pw;
      saveSettings();
      web->send(200, "text/plain", "saved, restarting");
      restartNow();
    });
    // The known networks (never a password); POST del=<i>, first=<i>, signin=0|1.
    web->on("/nets", HTTP_ANY, [this]() {
      if (web->method() == HTTP_POST) {
        if (web->hasArg("del")) wlan.remove(web->arg("del").toInt());
        if (web->hasArg("first")) wlan.toFront(web->arg("first").toInt());
        if (web->hasArg("signin")) { if (web->arg("signin").toInt()) wlan.startRelay(true); else wlan.stopRelay(); }
      }
      String j = "{\"now\":\""; jsonEscape(j, WiFi.status() == WL_CONNECTED ? cfg.ssid.c_str() : "");
      j += "\",\"internet\":" + String(wlan.internet) + ",\"signin\":" + String(wlan.relay ? 1 : 0) + ",\"ap\":\"" + String(g_apName) +
           "\",\"phones\":" + String(wlan.relay ? WiFi.softAPgetStationNum() : 0) + ",\"nets\":[";
      for (int i = 0; i < wlan.count; i++) {
        if (i) j += ',';
        j += "{\"ssid\":\""; jsonEscape(j, wlan.nets[i].ssid);
        j += "\",\"lock\":" + String(wlan.nets[i].pass[0] ? 1 : 0) + ",\"page\":" + String(wlan.nets[i].portal) + "}";
      }
      j += "]}";
      web->send(200, "application/json", j);
    });
    // The HW-775 switches the 5 V off; only its own button brings them back.
    web->on("/off", HTTP_POST, [this]() {
      if (!power.valid) { web->send(409, "text/plain", "no battery parts"); return; }
      web->send(200, "text/plain", "switching off");
      power.offWanted = true;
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
    g_updateAt = millis();                   // the display task stops drawing (see Vfd.h)
    delay(60);                               // let a frame in progress finish
    vfd.splash("Update", "do not switch off");
    if (radio.playing) radio.stop();         // the whole Wi-Fi for the update (it plays again after the restart)
    if (Update.isRunning()) Update.abort();   // an upload cut off by Wi-Fi left one open
    Update.begin(UPDATE_SIZE_UNKNOWN);
  }
  void writeUpdate(uint8_t *buf, size_t n) {
    g_updateAt = millis();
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
    g_updateAt = 0;                          // failed: the display goes on
  }

  uint32_t troubleAt = 0;                  // the last second with trouble in the loss log (roam() reads it)

  /** Once a second: was there trouble with the sound? Extends the last entry while it goes on. */
  void lossWatch(uint32_t now) {
    static uint32_t at = 0, holes0, filled0, under0, over0, late0, lastBad = 0, from = 0;
    static uint32_t sHoles, sFilled, sUnder, sOver, sLate, sGap;
    static int sRssi;
    if (now - at < 1000) return;
    bool first = at == 0;
    at = now;
    uint32_t h = audio.holes, f = audio.filled, u = audio.underruns, o = audio.overruns, l = audio.late;
    uint32_t gap = audio.gapMax;
    audio.gapMax = 0;
    if (first) { holes0 = h; filled0 = f; under0 = u; over0 = o; late0 = l; return; }
    uint32_t dh = h - holes0, df = f - filled0, du = u - under0, dov = o - over0, dl = l - late0;
    holes0 = h; filled0 = f; under0 = u; over0 = o; late0 = l;
    uint32_t lost = dh > df ? dh - df : 0;
    bool bad = lost || du || dov || dl || (audio.live && gap > 150);
    if (!bad) return;
    int rssi = WiFi.RSSI();
    if (!lastBad || now - lastBad > 3000) {
      // A new stretch.
      g_lossPos = (g_lossPos + 1) % 8;
      from = now / 1000;
      sHoles = sFilled = sUnder = sOver = sLate = sGap = 0;
      sRssi = rssi;
    }
    lastBad = now;
    troubleAt = now;
    sHoles += dh; sFilled += df; sUnder += du; sOver += dov; sLate += dl;
    if (gap > sGap) sGap = gap;
    if (rssi < sRssi) sRssi = rssi;
    snprintf(g_lossLog[g_lossPos], sizeof g_lossLog[0],
             "%lu-%lu s: lost %lu of %lu gaps, under %lu, over %lu, late %lu, no packet %lu ms, %d dBm, blk %u",
             (unsigned long)from, (unsigned long)(now / 1000), (unsigned long)(sHoles > sFilled ? sHoles - sFilled : 0), (unsigned long)sHoles,
             (unsigned long)sUnder, (unsigned long)sOver, (unsigned long)sLate, (unsigned long)sGap, sRssi,
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  }

  /**
   * Roaming. The ESP32 stays on the access point it joined. After the reset button while verpixeld sends,
   * the near one still holds the old link (a hard reset says no goodbye) and does not take the board back
   * at once: it then joins a far one (seen: -74 dBm on channel 1 next to -37 dBm on 11) and stays there,
   * with sound full of gaps (also seen: -60 dBm on channel 6, a third of the packets lost, no -65 to
   * catch it). So all channels are scanned 20 s after each connection, when the sound has trouble (at most
   * every 2 minutes) and after 15 s below -65 dBm (at most every 5 minutes); an access point of the same
   * network at least 8 dB stronger -> move to it. Not on a strong link (-45 dBm or better): nothing to win.
   * A scan costs some 100 ms of sound.
   */
  void roam(uint32_t now) {
    static uint32_t weakSince = 0, lastScan = 0, connectedAt = 0;
    static bool scanning = false, firstLook = false;
    if (g_apMode || wlan.relay || WiFi.status() != WL_CONNECTED) { weakSince = 0; connectedAt = 0; return; }
    if (!connectedAt) { connectedAt = now; firstLook = true; }
    if (scanning) {
      int n = WiFi.scanComplete();
      if (n == WIFI_SCAN_RUNNING) return;
      scanning = false;
      if (n < 0) return;
      int cur = WiFi.RSSI(), best = -1;
      String curB = WiFi.BSSIDstr();
      for (int i = 0; i < n; i++)
        if (WiFi.SSID(i) == cfg.ssid && WiFi.BSSIDstr(i) != curB && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)))
          best = i;
      char t[48];
      if (best >= 0 && WiFi.RSSI(best) >= cur + 8) {
        uint8_t bssid[6];
        memcpy(bssid, WiFi.BSSID(best), 6);
        int ch = WiFi.channel(best);
        snprintf(t, sizeof t, "%d dBm -> %d dBm ch %d", cur, (int)WiFi.RSSI(best), ch);
        wifiNote(t);
        WiFi.scanDelete();
        WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str(), ch, bssid);
      } else {
        snprintf(t, sizeof t, "%d dBm, nothing better", cur);
        wifiNote(t);
        WiFi.scanDelete();
      }
      return;
    }
    int rssi = WiFi.RSSI();
    if (rssi == 0 || rssi >= -45) { weakSince = 0; firstLook = false; return; }
    bool look = false;
    if (firstLook && now - connectedAt > 20000) { firstLook = false; look = true; }
    // The radio holds seconds of sound and gives a short gap at each start or seek: with a fair link that is no
    // reason, and the scan itself kept the network away for seconds (a seek took 15 s instead of 2).
    bool fair = radio.source == SRC_RADIO && rssi >= -60;
    if (!fair && troubleAt && now - troubleAt < 3000 && (!lastScan || now - lastScan > 120000)) look = true;
    if (rssi < -65) {
      if (!weakSince) weakSince = now;
      if (now - weakSince > 15000 && (!lastScan || now - lastScan > 300000)) look = true;
    } else {
      weakSince = 0;
    }
    if (look) {
      lastScan = now;
      scanning = WiFi.scanNetworks(true, false, false, 120) == WIFI_SCAN_RUNNING;
    }
  }

  void loop() {
    {   // the longest the main loop (and with it the web page) stood still
      uint32_t t = millis();
      static uint32_t last = t;
      if (t - last > g_loopMax && t > 30000) { g_loopMax = t - last; g_loopMaxAt = t / 1000; }
      last = t;
    }
    if (g_webRebuild && web) {   // the self-check found the page dead: a new server, a new listening socket
      g_webRebuild = false;
      g_webFixes++;
      web->stop();
      delete web;
      web = nullptr;
      startWeb(g_apMode ? 80 : 5000);
      Serial.println("[web] server rebuilt");
    }
    if (web) web->handle();
    lossWatch(millis());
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

    // Set-up by hand and no phone came for 5 minutes: back to the known networks.
    static uint32_t phoneAt = 0;
    if (WiFi.softAPgetStationNum() > 0) phoneAt = now;
    if (wlan.setup && wlan.count && now - phoneAt > 5 * 60000u) restartNow();
    wlan.seek(now, everConnected);
    wlan.watch(now);
    roam(now);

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
