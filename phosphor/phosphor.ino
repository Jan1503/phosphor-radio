/*--------------------------------------------------------------------------------------
  Phosphor: a Wi-Fi radio and speaker with a glowing VFD, on an ESP32-S3.

  Sources    internet radio (radio-browser.info), AirPlay 1 from iPhone/iPad/Mac, and verpixeld
             (PixTone over UDP 7779): the board is a speaker for verpixeld too.
  Display    Noritake GU128X64-800B VFD (serial, software clock): now playing with cover or
             station logo, views (spectrum, VU, ...), animations, clocks with the weather. Burn-in aware.
  Control    one rotary encoder: turn = volume, click = play/pause, hold = menu (carousel).
  Network    Wi-Fi (2.4 GHz). Without saved Wi-Fi (or the knob or BOOT held at start) the board opens
             "phosphor-XXXX"; its page at 192.168.4.1 sets it. Web page and /status on port 5000,
             update with  curl -H "Expect:" --data-binary @phosphor.ino.bin http://<ip>:5000/update

  verpixeld finds it like every one of its audio boards: GET /status on port 5000,
  "kind":"verpixeld-audio", "board":"esp32-speaker" (kept as they are for verpixeld).

  Build: Arduino ESP32 core 3.0.x, U8g2, ESP32-audioI2S, ArduinoJson; see the README.
--------------------------------------------------------------------------------------*/

#include <WiFi.h>
#include <AsyncUDP.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <Update.h>
#include <ESP_I2S.h>
#include <U8g2lib.h>
#include "soc/gpio_reg.h"
#include "esp_wifi.h"
#include "esp_ota_ops.h"
#include "esp_task_wdt.h"

#define FW_VERSION "0.18.0"
#define PRODUCT "Phosphor"

#include "Board.h"

// ---- settings (NVS) -------------------------------------------------------------------------------
struct Settings {
  String ssid, pass, name;
  uint8_t volume = 40;        // the board's own level, 0..100
  bool muted = false;
  bool vfd = true;            // a VFD is connected
  uint8_t vfdBright = 0;      // 0 = 100 % .. 15 = 6 % (Noritake order)
  uint32_t vfdKhz = 500;      // software clock for the VFD
  uint8_t encSteps = 4;       // quadrature transitions per detent (4 for most KY-040, 2 for half-step)
  bool encReverse = false;
  uint16_t cushionStart = 100; // jitter cushion at a stream start, ms
  bool stereo = true;         // two MAX98357A (left/right by their SD pins); off = one amp, mono mix
  bool speaker = true;        // the amps play; off = line out (PCM5102A) only, the amp's SD held low
  uint16_t dupMs = 45;        // verpixeld sends each packet again this much later; 0 = no copies
  bool onlyBG = true;         // Wi-Fi 802.11b/g only, no 802.11n aggregation (stalls with U7 APs); restart
  int8_t bass = 0;            // bass bell at bassHz, -6..+6 dB
  uint16_t bassHz = 160;      // where the bass bell sits (BassFreqs)
  int8_t treble = 0;          // high shelf at 4 kHz, -6..+6 dB
  int8_t balance = 0;         // -10 (left only) .. +10 (right only)
  uint8_t view = 0;           // 0 now playing, 1 VU needles, 2 LED level, 3 spectrum, 4 scope, 5 goniometer, 6 clock
  uint8_t idleMode = 1;       // idle: 0 the plain clock, 1 starfield with a drifting clock, 2 the scenes in turn
  uint8_t sceneMin = 0;       // the animations change among themselves every n minutes (0 = no)
  uint8_t anim = 0;           // the animation (Pioneer scene) the view gives way to: 0 none, 1.. the scenes
  uint8_t animAfter = 2;      // ... after this many minutes without the knob, while something plays
  bool festive = true;        // 24 and 31 December: the scene of the day by itself
  bool nightDim = true;       // 22:00 to 7:00 the display is darker
  bool logos = false;         // the station's logo on Now playing (32 px: often too small to read)
  String wxPlace;             // the town for the weather on the idle clocks ("" = none)
  float batFactor = 2.7407f;  // cell voltage / pin voltage: 47k and 27k, or as calibrated
  float wxLat = 0, wxLon = 0; // its coordinates, found once by geocoding
};
static Settings cfg;
static Preferences prefs;

static void loadSettings() {
  prefs.begin("speaker", true);
  cfg.ssid = prefs.getString("ssid", "");
  cfg.pass = prefs.getString("pass", "");
  cfg.name = prefs.getString("name", "");
  cfg.wxPlace = prefs.getString("wxplace", "");
  cfg.wxLat = prefs.getFloat("wxlat", 0);
  cfg.wxLon = prefs.getFloat("wxlon", 0);
  cfg.volume = prefs.getUChar("vol", 40);
  cfg.muted = prefs.getBool("mute", false);
  cfg.vfd = prefs.getBool("vfd", true);
  cfg.vfdBright = prefs.getUChar("vfdb", 0);
  cfg.vfdKhz = prefs.getUInt("vfdk", 500);
  cfg.encSteps = prefs.getUChar("encs", 4);
  cfg.encReverse = prefs.getBool("encr", false);
  cfg.cushionStart = prefs.getUShort("cush", 100);
  cfg.stereo = prefs.getBool("st", true);
  cfg.speaker = prefs.getBool("spk", true);
  cfg.dupMs = prefs.getUShort("dupms", 45);
  cfg.onlyBG = prefs.getBool("bg", true);
  cfg.bass = prefs.getChar("bass", 0);
  cfg.bassHz = prefs.getUShort("bassf", 160);
  cfg.treble = prefs.getChar("treb", 0);
  cfg.balance = prefs.getChar("bal", 0);
  cfg.view = prefs.getUChar("view", 0);
  cfg.idleMode = prefs.getUChar("idlem", prefs.getBool("stars", true) ? 1 : 0);
  cfg.sceneMin = prefs.getUChar("scmin", 0);
  cfg.anim = prefs.getUChar("anim", 0);
  cfg.animAfter = prefs.getUChar("animaft", 2);
  if (cfg.view >= 7) { cfg.anim = cfg.view - 6; cfg.view = 0; }   // a scene as the view (before 0.7): now the animation
  cfg.festive = prefs.getBool("festive", true);
  cfg.nightDim = prefs.getBool("night", true);
  cfg.logos = prefs.getBool("logos", false);
  cfg.batFactor = prefs.getFloat("batf", 2.7407f);
  prefs.end();
}

static void saveSettings() {
  prefs.begin("speaker", false);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.pass);
  prefs.putString("name", cfg.name);
  prefs.putString("wxplace", cfg.wxPlace);
  prefs.putFloat("wxlat", cfg.wxLat);
  prefs.putFloat("wxlon", cfg.wxLon);
  prefs.putUChar("vol", cfg.volume);
  prefs.putBool("mute", cfg.muted);
  prefs.putBool("vfd", cfg.vfd);
  prefs.putUChar("vfdb", cfg.vfdBright);
  prefs.putUInt("vfdk", cfg.vfdKhz);
  prefs.putUChar("encs", cfg.encSteps);
  prefs.putBool("encr", cfg.encReverse);
  prefs.putUShort("cush", cfg.cushionStart);
  prefs.putBool("st", cfg.stereo);
  prefs.putBool("spk", cfg.speaker);
  prefs.putUShort("dupms", cfg.dupMs);
  prefs.putBool("bg", cfg.onlyBG);
  prefs.putChar("bass", cfg.bass);
  prefs.putUShort("bassf", cfg.bassHz);
  prefs.putChar("treb", cfg.treble);
  prefs.putChar("bal", cfg.balance);
  prefs.putUChar("view", cfg.view);
  prefs.putUChar("idlem", cfg.idleMode);
  prefs.putUChar("scmin", cfg.sceneMin);
  prefs.putUChar("anim", cfg.anim);
  prefs.putUChar("animaft", cfg.animAfter);
  prefs.putBool("festive", cfg.festive);
  prefs.putBool("night", cfg.nightDim);
  prefs.putBool("logos", cfg.logos);
  prefs.putFloat("batf", cfg.batFactor);
  prefs.end();
}

// Volume and mute save a few seconds after the last change (no flash writes while turning).
static uint32_t g_saveDue = 0;
static void saveSoon() { g_saveDue = millis() + 3000; }

// ---- what the host told us -----------------------------------------------------------------------
enum PlayState : uint8_t { Stopped = 0, Playing = 1, Paused = 2 };
struct HostState {
  char title[100] = "";
  uint8_t state = Stopped;
  uint8_t playFlags = 0;
  uint32_t posMs = 0, durMs = 0, posAt = 0;   // position at millis() posAt
  uint8_t setFlags = 0;                       // VSET flags (radio = 8)
  uint8_t panelBright = 0xFF;                 // VSET byte 13: 1..100, 0xFF = own setting
  uint8_t wallBright = 0;                     // VSET byte 5: the wall's brightness, 0..100
  uint16_t sleepMin = 0;                      // VSET 6..7: sleep timer, minutes left
  uint16_t alarmMin = 0xFFFF;                 // VSET 10..11: alarm time (minute of the day), 0xFFFF none
  uint8_t alarmDays = 0;                      // VSET 12: weekdays, bit 0 Monday; 0 once
  int32_t clockOffset = -1;                   // seconds of the day at millis() 0, -1 unknown
  uint32_t lastSeen = 0;                      // millis() of the last control datagram
  bool hostVolume = false;                    // VVOL applied (RAM only)
  uint8_t vvol = 0;
  bool vmute = false;
};
static HostState host;
static portMUX_TYPE hostMux = portMUX_INITIALIZER_UNLOCKED;

// One volume: the knob, the web page and verpixeld's VVOL all set cfg.volume; only the knob and the web
// page save it. verpixeld reads it back from /status and passes a turn on to the other panels.
// The alarm fades in and the sleep timer fades out by overriding the level for a while (-1 = no); standby
// silences the board whatever the level.
static volatile bool g_standby = false;
static volatile int16_t g_volOverride = -1;
static uint8_t effectiveVolume() { return g_volOverride >= 0 ? (uint8_t)g_volOverride : cfg.volume; }
static bool effectiveMute() { return g_standby || (cfg.muted && g_volOverride < 0); }

/** The local time from NTP (Europe/Berlin), false until it is known. */
static bool localTm(struct tm &t) {
  time_t s = time(nullptr);
  if (s < 1700000000) return false;
  localtime_r(&s, &t);
  return true;
}

static int secondsOfDay() {
  struct tm t;
  if (localTm(t)) return t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;   // NTP first, verpixeld's clock else
  if (host.clockOffset < 0) return -1;
  return (int)((host.clockOffset + millis() / 1000) % 86400);
}

static uint32_t positionMs() {
  if (host.state != Playing) return host.posMs;
  uint32_t p = host.posMs + (millis() - host.posAt);
  return host.durMs && p > host.durMs ? host.durMs : p;
}

// verpixeld's lists (VLST, long names from VLSX): 1 favorites, 2 radio, 3 wall layouts, for the menu.
static const int ListMax = 48, NameLen = 64;
struct PanelListData {
  uint8_t gen = 0, total = 0, active = 0xFF, def = 0xFF;
  bool longNames = false;
  char names[ListMax][NameLen];
};
static PanelListData g_lists[3];

static char g_hostname[40];

// ---- safe boot ---------------------------------------------------------------------------------------
// A new firmware (update over Wi-Fi or USB) starts as "pending". It counts as good only after it ran 60 s
// with sound, display and network tasks alive; a crash or hang before that and the bootloader goes back to
// the firmware before. The Arduino core would mark it good at once; this tells it to wait.
// The core declares it in C (esp32-hal-misc.c); a C++ definition would not replace its weak "false".
extern "C" bool verifyRollbackLater() { return true; }

static bool g_fwConfirmed = false;
static const char *g_fwState = "running";

static void confirmFirmware(const char *why) {
  if (g_fwConfirmed) return;
  g_fwConfirmed = true;
  const esp_partition_t *run = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
    g_fwState = "confirmed";
    Serial.printf("[boot] new firmware confirmed (%s)\n", why);
  } else {
    g_fwState = "valid";   // flashed over USB, or confirmed on an earlier start
  }
}

/** Restart on purpose (settings, Wi-Fi, update): a firmware that got this far is fine, keep it. */
static void restartNow() {
  if (millis() > 10000) confirmFirmware("restart on request");
  delay(300);
  ESP.restart();
}

static const char *resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "watchdog int";
    case ESP_RST_TASK_WDT: return "watchdog task";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brown-out";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_USB: return "USB";
    default: return "other";
  }
}
static TaskHandle_t g_vfdTask = nullptr;   // the display task, woken at once for the volume overlay
static volatile bool g_volumeOverlay = false;
// The knob: when it was used last (the animation waits for quiet), and whether an animation shows (then a
// click only leaves it).
static volatile uint32_t g_lastKnob = 0;
static volatile int g_previewView = -1;        // /preview: a view or scene shown for a while, nothing saved
static volatile uint32_t g_previewUntil = 0;
static volatile uint32_t g_previewMidnight = 0;   // a pretended New Year for the preview (ms, 0 = the real one)
static volatile bool g_animShown = false;
static uint32_t g_volumeShownAt = 0;

// Defined further down (Menu.h, Net.h), used by the display.
static bool menuDraw(uint32_t now); static bool menuIsOpen();
static void drawToast(uint32_t now);
static void sendWallSpectrum();
static void toast(const char *text);

// What the knob does (Input.h makes them, Menu.h acts on them; /ui on the web page sends them too).
enum class Ev : uint8_t { Turn, Click, Double, Hold, PressTurn, LongHold };
static void uiEvent(Ev e, int d);

#include "Smoke.h"
#include "Player.h"
#include "History.h"
#include "Radio.h"
#include "Pictures.h"
#include "Weather.h"
#include "AirPlay.h"
#include "Music.h"
#include "Alarm.h"
#include "Wlan.h"
#include "Power.h"
#include "Vfd.h"
#include "Net.h"
#include "Menu.h"
#include "Input.h"

// ---- LED ------------------------------------------------------------------------------------------
static void updateLed() {
  static uint32_t next = 0;
  if ((int32_t)(millis() - next) < 0) return;
  next = millis() + 100;
  if (smoke.active()) { neopixelWrite(PIN_LED, (millis() / 500) % 2 ? 80 : 0, 0, 0); return; }   // red blink: smoke
  if (g_apMode) { neopixelWrite(PIN_LED, 0, 0, (millis() / 500) % 2 ? 30 : 0); return; }      // blue blink: set-up
  if (WiFi.status() != WL_CONNECTED) { neopixelWrite(PIN_LED, 0, 0, 25); return; }            // blue: Wi-Fi
  if (radio.source == SRC_VERPIXELD && millis() - host.lastSeen > 5000) {                    // red: no verpixeld
    neopixelWrite(PIN_LED, 25, 0, 0);
    return;
  }
  if (audio.live) {                                                                            // white: plays
    uint8_t v = 4 + (uint8_t)(audio.levelPeak * 40);
    neopixelWrite(PIN_LED, v, v, v);
    return;
  }
  neopixelWrite(PIN_LED, 0, 20, 0);                                                            // green: ready
}

// ---- serial console --------------------------------------------------------------------------------
static void serialHelp() {
  Serial.println(
    "commands:\n"
    "  s                 status\n"
    "  wifi <ssid> <pw>  set Wi-Fi and restart (quotes not needed; the password is the rest of the line)\n"
    "  vol <0..100>      volume, mute toggles mute\n"
    "  vfd on|off        a VFD is connected\n"
    "  vfdb <0..15>      VFD brightness (0 = brightest)\n"
    "  vfdk <kHz>        VFD clock (100..5000)\n"
    "  enc <steps> [r]   encoder transitions per detent (2 or 4), r = reverse\n"
    "  cush <ms>         jitter cushion at a stream start (40..300)\n"
    "  stereo on|off     two amps left/right, or one amp with the mono mix (restart)\n"
    "  speaker on|off    the amp plays; off = line out only\n"
    "  tone l|r|lr       1 kHz test tone for 3 s on the left, right or both channels\n"
    "  dup <ms>          verpixeld sends each packet again this much later (0 off, 8..225)\n"
    "  bg on|off         Wi-Fi 802.11b/g only (no 802.11n aggregation), restart\n"
    "  radio <url>       play a station; radio stop, radio fav <n> (favorite n), radio v (back to verpixeld)\n"
    "  name <name>       board name\n"
    "  reboot");
}

static void printStatus() {
  Serial.printf("[spk] %s %s ip %s rssi %d | vol %u%s%s | %s fill %u ms target %u ms | und %lu ovr %lu lost %lu | "
                "host %s | vfd %s %u kHz frame %.1f ms\n",
                g_hostname, FW_VERSION, WiFi.localIP().toString().c_str(), WiFi.RSSI(), effectiveVolume(),
                effectiveMute() ? " muted" : "", host.hostVolume ? " (verpixeld)" : "",
                audio.live ? "live" : "idle", audio.fillMs(), audio.targetMs, (unsigned long)audio.underruns,
                (unsigned long)audio.overruns, (unsigned long)audio.lost(),
                millis() - host.lastSeen < 5000 ? "seen" : "away", cfg.vfd ? "on" : "off", (unsigned)cfg.vfdKhz,
                vfd.lastFlushUs / 1000.0);
}

static void handleSerial() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\r' && c != '\n') { line += c; continue; }
    line.trim();
    if (!line.length()) continue;
    String cmd = line, arg = "";
    int sp = line.indexOf(' ');
    if (sp > 0) { cmd = line.substring(0, sp); arg = line.substring(sp + 1); arg.trim(); }
    if (cmd == "h" || cmd == "?") serialHelp();
    else if (cmd == "s") printStatus();
    else if (cmd == "net") {   // sockets, TCP connections, internal heap; the web self-check's last miss
      char d[96];
      netDiag(d, sizeof d);
      char w[80] = "no web server";
      if (net.web) net.web->describe(w, sizeof w);
      Serial.printf("[net] %s | %s (ap %d) | web checks %lu, misses %u, rebuilt %u | last miss: %s\n", d,
                    w, g_apMode ? 1 : 0, (unsigned long)g_webChecks, g_webFails, g_webFixes, g_webLastMagic == 0x57454231 ? g_webLast : "none");
    }
    else if (cmd == "wifi") {
      int s2 = arg.indexOf(' ');
      cfg.ssid = s2 > 0 ? arg.substring(0, s2) : arg;
      cfg.pass = s2 > 0 ? arg.substring(s2 + 1) : "";
      wlan.add(cfg.ssid.c_str(), cfg.pass.c_str());
      saveSettings();
      Serial.println("[spk] Wi-Fi saved, restarting");
      restartNow();
    }
    else if (cmd == "vol") { setOwnVolume(arg.toInt()); printStatus(); }
    else if (cmd == "mute") { setOwnMute(!cfg.muted); printStatus(); }
    else if (cmd == "vfd") { cfg.vfd = arg != "off"; saveSettings(); if (cfg.vfd) vfd.begin(); printStatus(); }
    else if (cmd == "vfdb") { cfg.vfdBright = constrain(arg.toInt(), 0, 15); saveSettings(); }
    else if (cmd == "vfdk") { cfg.vfdKhz = constrain(arg.toInt(), 100, 5000); saveSettings(); vfd.updateTiming(); }
    else if (cmd == "enc") {
      cfg.encSteps = constrain(arg.toInt(), 1, 4);
      cfg.encReverse = arg.endsWith("r");
      saveSettings();
      Serial.printf("[spk] encoder %u per detent%s\n", cfg.encSteps, cfg.encReverse ? ", reversed" : "");
    }
    else if (cmd == "cush") { cfg.cushionStart = constrain(arg.toInt(), 40, 300); saveSettings(); }
    else if (cmd == "stereo") { cfg.stereo = arg != "off"; saveSettings(); Serial.println("[spk] saved, restart to apply"); }
    else if (cmd == "speaker") { cfg.speaker = arg != "off"; saveSettings(); Serial.printf("[spk] speaker %s\n", cfg.speaker ? "on" : "off"); }
    else if (cmd == "dup") { int v = arg.toInt(); cfg.dupMs = v <= 0 ? 0 : constrain(v, 8, 225); saveSettings(); printStatus(); }
    else if (cmd == "bg") { cfg.onlyBG = arg != "off"; saveSettings(); Serial.println("[spk] saved, restart to apply"); }
    else if (cmd == "tone") { audio.tone(arg == "l" ? 1 : arg == "r" ? 2 : 3); Serial.println("[spk] tone 3 s"); }
    else if (cmd == "mem") {
      Serial.printf("[mem] internal free %u, largest %u, min %u | PSRAM free %u | wifi %d ip %s gw %s\n",
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                    (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)ESP.getFreePsram(),
                    (int)WiFi.status(), WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str());
    }
    else if (cmd == "radio") {
      if (arg == "stop") radio.stop();
      else if (arg == "v") radio.toVerpixeld();
      else if (arg.startsWith("fav")) radio.playFav(arg.substring(3).toInt());
      else if (arg.startsWith("http")) radio.play("", arg.c_str());
      else if (arg == "top" || arg.startsWith("tag:") || arg.startsWith("name:")) {
        radio.foundQuery[0] = 0;
        radio.browse(arg.c_str(), arg.c_str());
        uint32_t t0 = millis();
        while (radio.browsing && millis() - t0 < 15000) delay(50);
        for (int i = 0; i < radio.foundCount; i++) Serial.printf("  %2d %s  %s\n", i, radio.found[i].name, radio.found[i].url);
      }
      Serial.printf("[radio] %s %s %s\n", radio.source ? "radio" : "verpixeld", radio.station, radio.streamTitle);
    }
    else if (cmd == "name") { cfg.name = arg; saveSettings(); Serial.println("[spk] name saved, applies after restart"); }
    else if (cmd == "reboot") restartNow();
    else Serial.println("? (h for help)");
    line = "";
  }
}

// ---- main -------------------------------------------------------------------------------------------
void setup() {
  // loop() (web page, menu time-out, serial) shares CPU 1 with the radio decoder and the display (priority 2);
  // at the default 1 it waited behind them and the web page answered late.
  vTaskPrioritySet(nullptr, 2);
  Serial.begin(115200);
  Serial.printf("[boot] %s on %s, reset: %s, PSRAM %u KB\n", FW_VERSION, BOARD_NAME, resetReason(),
                (unsigned)(ESP.getPsramSize() / 1024));
  pinMode(PIN_BOOT, INPUT_PULLUP);
  neopixelWrite(PIN_LED, 0, 0, 20);
  loadSettings();

  // The factory MAC from eFuse (WiFi.macAddress() reads zeros before Wi-Fi is up).
  uint64_t mac = ESP.getEfuseMac();
  uint8_t m4 = (uint8_t)(mac >> 32), m5 = (uint8_t)(mac >> 40);
  if (cfg.name.length()) snprintf(g_hostname, sizeof g_hostname, "%s", cfg.name.c_str());
  else snprintf(g_hostname, sizeof g_hostname, "phosphor-%02x%02x", m4, m5);

  if (cfg.vfd) vfd.begin();
  power.begin();

  audio.begin();
  input.begin();

  // The knob (or BOOT) held for 3 s at start, or "New, by phone" in the menu: Wi-Fi set-up even with saved Wi-Fi.
  bool forceSetup = g_setupOnce == SetupMagic;
  g_setupOnce = 0;
  auto held = [] { return digitalRead(PIN_ENC_SW) == LOW || digitalRead(PIN_BOOT) == LOW; };
  if (!forceSetup && held()) {
    uint32_t t0 = millis();
    while (held() && millis() - t0 < 3000) delay(10);
    forceSetup = millis() - t0 >= 3000;
  }
  net.begin(forceSetup);
  songs.begin();     // before the radio: its first title comes at once
  radio.begin();
  if (radio.available) pictures.begin();
  if (radio.available) { music.begin(); radio.trackEnd = Music::onTrackEnd; }
  weather.begin();
  airplay.begin();
  if (!music.resumeAtStart()) radio.resume();   // the track or the station that played when the board went off
  alarmClock.load();
  vfd.startTask();
  Serial.printf("[spk] %s %s ready. h for help.\n", g_hostname, FW_VERSION);
}

void loop() {
  handleSerial();
  net.loop();
  menuLoop();
  alarmClock.loop();
  updateLed();
  power.loop();
  radio.noteOn();
  // Firmware good after 60 s with the tasks alive (they feed the watchdog; a hang restarts before this),
  // and with memory left for Wi-Fi: a build that ate the internal RAM kept Wi-Fi "connected" but deaf
  // (no ping, no web page) and must not be kept. It stays on probation; the next restart goes back.
  if (!g_fwConfirmed && millis() > 60000 && (g_apMode || WiFi.status() == WL_CONNECTED) &&
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > 24 * 1024)
    confirmFirmware("60 s running");
  if (g_saveDue && (int32_t)(millis() - g_saveDue) >= 0) {
    g_saveDue = 0;
    saveSettings();
  }
  delay(1);
}
