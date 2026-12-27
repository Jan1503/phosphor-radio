// Pins per board, chosen by the build: with octal PSRAM (PSRAM=opi) it is the ESP32-S3-DevKitC-1 style board
// with the N16R8 module (16 MB flash, 8 MB octal PSRAM); otherwise the Waveshare ESP32-S3-Zero.
// -DBOARD_N16R8 forces the first.
//
// N16R8: GPIO 35-37 belong to the octal PSRAM, 19/20 to USB, 43/44 to the UART, 0/3/45/46 are strapping
// pins, 48 is the RGB LED. Everything below keeps clear of them. The VFD keeps the same GPIO numbers on both
// boards (9-13), so its level shifter wiring does not change.
#pragma once

#if defined(BOARD_N16R8) || defined(CONFIG_SPIRAM_MODE_OCT)
#define BOARD_NAME "ESP32-S3-N16R8"
#define HAS_RADIO 1                 // internet radio: needs the PSRAM and the 3 MB app partition
static const int PIN_ENC_A = 16;    // rotary encoder CLK
static const int PIN_ENC_B = 17;    // rotary encoder DT
static const int PIN_ENC_SW = 18;   // rotary encoder push button (to GND)
static const int PIN_I2S_BCLK = 4;  // MAX98357A BCLK, PCM5102A BCK
static const int PIN_I2S_LRC = 5;   // MAX98357A LRC, PCM5102A LCK
static const int PIN_I2S_DOUT = 6;  // MAX98357A DIN, PCM5102A DIN
static const int PIN_AMP_SD = 7;    // MAX98357A SD in mono with one amp (stereo: wired at the amps)
static const int PIN_DAC_MUTE = 15; // PCM5102A XSMT: high = sound, low = soft mute
static const int PIN_VFD_SCK = 9;   // via level shifter to CN1 21
static const int PIN_VFD_DATA = 10; // CN1 15 (RXD)
static const int PIN_VFD_CSS = 11;  // CN1 23
static const int PIN_VFD_CD = 12;   // CN1 19
static const int PIN_VFD_RES = 13;  // CN1 26
static const int PIN_LED = 48;      // WS2812 on the board
static const int PIN_BOOT = 0;
static const int PIN_KEY_SOURCE = 1;  // optional push button to GND: next source
static const int PIN_KEY_FAV = 2;     // optional push button to GND: next favorite
static const int PIN_BAT = 8;         // optional, Power.h: BAT+ -47k- here -27k- GND
static const int PIN_VIN = 14;        // optional: charger's 5 V -100k- here -150k- GND
static const int PIN_OFF = 21;        // optional: -10k- base of a BC547 across the HW-775's button
#else
#define BOARD_NAME "ESP32-S3-Zero"
#define HAS_RADIO 0                 // no PSRAM, 1.25 MB app partition: verpixeld only
static const int PIN_ENC_A = 1;
static const int PIN_ENC_B = 2;
static const int PIN_ENC_SW = 3;
static const int PIN_I2S_BCLK = 4;
static const int PIN_I2S_LRC = 5;
static const int PIN_I2S_DOUT = 6;
static const int PIN_AMP_SD = 7;
static const int PIN_DAC_MUTE = -1;   // the Zero has no pin to spare for it; PCM5102A XSMT then to 3V3
static const int PIN_VFD_SCK = 9;
static const int PIN_VFD_DATA = 10;
static const int PIN_VFD_CSS = 11;
static const int PIN_VFD_CD = 12;
static const int PIN_VFD_RES = 13;
static const int PIN_LED = 21;
static const int PIN_BOOT = 0;
static const int PIN_KEY_SOURCE = -1;
static const int PIN_KEY_FAV = -1;
static const int PIN_BAT = -1;
static const int PIN_VIN = -1;
static const int PIN_OFF = -1;
#endif
