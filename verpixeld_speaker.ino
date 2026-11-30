/*--------------------------------------------------------------------------------------
  verpixeld speaker: a small Wi-Fi speaker for verpixeld on an ESP32-S3-Zero.

  Sound      PixTone over UDP 7779 (48 kHz stereo s16le, 7.5 ms per datagram), mixed to mono
             for a MAX98357A on I2S. Adaptive jitter cushion as on the reTerminal.
  Display    optional Noritake GU128X64-800B VFD (serial, software clock): title, time,
             spectrum from the sound that plays, volume, clock. Burn-in aware.
  Control    rotary encoder: turn = volume, press = play/pause, hold = mute,
             press + turn = next / previous. WS2812 on the board shows the state.
  Network    Wi-Fi only (2.4 GHz), power save off. Without saved Wi-Fi (or BOOT held at
             start) the board opens "verpixeld-speaker-XXXX"; its page at 192.168.4.1 sets it.
             Web page and /status on port 5000, update with
             curl -H "Expect:" --data-binary @verpixeld_speaker.ino.bin http://<ip>:5000/update

  verpixeld finds it like every audio board: GET /status on port 5000, "kind":"verpixeld-audio".
  "screen" tells verpixeld what to send: 0 no screen (sound, volume, play state only),
  1 small text screen (also title and clock). Never pictures, covers or lists.

  Build: Arduino ESP32 core 3.x, board "ESP32S3 Dev Module", USB CDC on boot enabled,
  4 MB flash; library U8g2.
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

#define FW_VERSION "spk-0.1"

// ---- pins (ESP32-S3-Zero, top view, USB up: left row 5V GND 3V3 1..6, right row TX RX 13..7) ----
static const int PIN_ENC_A = 1;     // rotary encoder CLK
static const int PIN_ENC_B = 2;     // rotary encoder DT
static const int PIN_ENC_SW = 3;    // rotary encoder push button (to GND)
static const int PIN_I2S_BCLK = 4;  // MAX98357A BCLK
static const int PIN_I2S_LRC = 5;   // MAX98357A LRC
static const int PIN_I2S_DOUT = 6;  // MAX98357A DIN
static const int PIN_AMP_SD = 7;    // MAX98357A SD: low = off (no hiss in pauses)
static const int PIN_VFD_SCK = 9;   // via level shifter to CN1 21
static const int PIN_VFD_DATA = 10; // CN1 15 (RXD)
static const int PIN_VFD_CSS = 11;  // CN1 23
static const int PIN_VFD_CD = 12;   // CN1 19
static const int PIN_VFD_RES = 13;  // CN1 26
static const int PIN_LED = 21;      // WS2812 on the board
static const int PIN_BOOT = 0;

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
  uint16_t dupMs = 45;        // verpixeld sends each packet again this much later; 0 = no copies
};
static Settings cfg;
static Preferences prefs;

static void loadSettings() {
  prefs.begin("speaker", true);
  cfg.ssid = prefs.getString("ssid", "");
  cfg.pass = prefs.getString("pass", "");
  cfg.name = prefs.getString("name", "");
  cfg.volume = prefs.getUChar("vol", 40);
  cfg.muted = prefs.getBool("mute", false);
  cfg.vfd = prefs.getBool("vfd", true);
  cfg.vfdBright = prefs.getUChar("vfdb", 0);
  cfg.vfdKhz = prefs.getUInt("vfdk", 500);
  cfg.encSteps = prefs.getUChar("encs", 4);
  cfg.encReverse = prefs.getBool("encr", false);
  cfg.cushionStart = prefs.getUShort("cush", 100);
  cfg.stereo = prefs.getBool("st", true);
  cfg.dupMs = prefs.getUShort("dupms", 45);
  prefs.end();
}

static void saveSettings() {
  prefs.begin("speaker", false);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.pass);
  prefs.putString("name", cfg.name);
  prefs.putUChar("vol", cfg.volume);
  prefs.putBool("mute", cfg.muted);
  prefs.putBool("vfd", cfg.vfd);
  prefs.putUChar("vfdb", cfg.vfdBright);
  prefs.putUInt("vfdk", cfg.vfdKhz);
  prefs.putUChar("encs", cfg.encSteps);
  prefs.putBool("encr", cfg.encReverse);
  prefs.putUShort("cush", cfg.cushionStart);
  prefs.putBool("st", cfg.stereo);
  prefs.putUShort("dupms", cfg.dupMs);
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
static uint8_t effectiveVolume() { return cfg.volume; }
static bool effectiveMute() { return cfg.muted; }

static int secondsOfDay() {
  if (host.clockOffset < 0) return -1;
  return (int)((host.clockOffset + millis() / 1000) % 86400);
}

static uint32_t positionMs() {
  if (host.state != Playing) return host.posMs;
  uint32_t p = host.posMs + (millis() - host.posAt);
  return host.durMs && p > host.durMs ? host.durMs : p;
}

static char g_hostname[40];
static TaskHandle_t g_vfdTask = nullptr;   // the display task, woken at once for the volume overlay
static volatile bool g_volumeOverlay = false;
static uint32_t g_volumeShownAt = 0;

#include "Audio.h"
#include "Vfd.h"
#include "Net.h"
#include "Input.h"

// ---- LED ------------------------------------------------------------------------------------------
static void updateLed() {
  static uint32_t next = 0;
  if ((int32_t)(millis() - next) < 0) return;
  next = millis() + 100;
  if (g_apMode) { neopixelWrite(PIN_LED, 0, 0, (millis() / 500) % 2 ? 30 : 0); return; }      // blue blink: set-up
  if (WiFi.status() != WL_CONNECTED) { neopixelWrite(PIN_LED, 0, 0, 25); return; }            // blue: Wi-Fi
  if (millis() - host.lastSeen > 5000) { neopixelWrite(PIN_LED, 25, 0, 0); return; }          // red: no verpixeld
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
    "  tone l|r|lr       1 kHz test tone for 3 s on the left, right or both channels\n"
    "  dup <ms>          verpixeld sends each packet again this much later (0 off, 8..225)\n"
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
    else if (cmd == "wifi") {
      int s2 = arg.indexOf(' ');
      cfg.ssid = s2 > 0 ? arg.substring(0, s2) : arg;
      cfg.pass = s2 > 0 ? arg.substring(s2 + 1) : "";
      saveSettings();
      Serial.println("[spk] Wi-Fi saved, restarting");
      delay(300);
      ESP.restart();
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
    else if (cmd == "dup") { int v = arg.toInt(); cfg.dupMs = v <= 0 ? 0 : constrain(v, 8, 225); saveSettings(); printStatus(); }
    else if (cmd == "tone") { audio.tone(arg == "l" ? 1 : arg == "r" ? 2 : 3); Serial.println("[spk] tone 3 s"); }
    else if (cmd == "name") { cfg.name = arg; saveSettings(); Serial.println("[spk] name saved, applies after restart"); }
    else if (cmd == "reboot") ESP.restart();
    else Serial.println("? (h for help)");
    line = "";
  }
}

// ---- main -------------------------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  pinMode(PIN_BOOT, INPUT_PULLUP);
  neopixelWrite(PIN_LED, 0, 0, 20);
  loadSettings();

  // The factory MAC from eFuse (WiFi.macAddress() reads zeros before Wi-Fi is up).
  uint64_t mac = ESP.getEfuseMac();
  uint8_t m4 = (uint8_t)(mac >> 32), m5 = (uint8_t)(mac >> 40);
  if (cfg.name.length()) snprintf(g_hostname, sizeof g_hostname, "%s", cfg.name.c_str());
  else snprintf(g_hostname, sizeof g_hostname, "verpixeld-speaker-%02x%02x", m4, m5);

  if (cfg.vfd) vfd.begin();

  audio.begin();
  input.begin();

  // BOOT held for 3 s at start: Wi-Fi set-up even with saved Wi-Fi.
  bool forceSetup = false;
  if (digitalRead(PIN_BOOT) == LOW) {
    uint32_t t0 = millis();
    while (digitalRead(PIN_BOOT) == LOW && millis() - t0 < 3000) delay(10);
    forceSetup = millis() - t0 >= 3000;
  }
  net.begin(forceSetup);
  vfd.startTask();
  Serial.printf("[spk] %s %s ready. h for help.\n", g_hostname, FW_VERSION);
}

void loop() {
  handleSerial();
  net.loop();
  updateLed();
  if (g_saveDue && (int32_t)(millis() - g_saveDue) >= 0) {
    g_saveDue = 0;
    saveSettings();
  }
  delay(1);
}
