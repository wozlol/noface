#pragma once

// Pins and switches of the keyboard build. Pin reasons are in ~/Projects/reface_jr/BUILD_HELP.md, the board is the YD-ESP32-S3
// N16R8 (16 MB flash, 8 MB octal PSRAM).

#include <stdint.h>

// ---- Keybed matrix, confirmed on hardware with ~/Projects/reface_jr/arduino/reface_jr ----------------------------------------
// Strobes drive LOW, sense lines pull up. 37 keys on slots 5-41 (slot = bk * 6 + position), slot 5 is C2 (MIDI 36).
static const int REFACE_BK_PINS[7] = {38, 39, 40, 41, 42, 2, 1};
static const int REFACE_MK_PINS[12] = {9, 46, 3, 8, 18, 17, 16, 15, 7, 6, 5, 4};
constexpr int REFACE_KEY_SLOT_OFFSET = 5;
constexpr int REFACE_LOWEST_NOTE = 36;
constexpr uint32_t REFACE_STROBE_SETTLE_US = 50; // the bring-up sketch's value
constexpr float REFACE_VEL_CALIBRATION = 478.0f; // MIDI = this - 100 * log10(microseconds between the two contacts)
constexpr uint32_t REFACE_VEL_SLOWEST_US = 60000;
constexpr uint8_t REFACE_KEY_CHANNEL = 0;        // MIDI channel 1

// ---- Panel buttons, each in a free BK0 cell: one leg to board pin 38, the other to a 1N4148's black band, its plain end to the
// sense pin. The value is the MK index, board pin in the comment. -1 leaves a button out.
constexpr int REFACE_CELL_FW = 0;    // board pin 9. The FoxWizard button, Button Action in Patchling
constexpr int REFACE_CELL_SHIFT = 2; // board pin 3. Held: Shift. Two taps: Shift stays on until the next press
constexpr int REFACE_CELL_SPARE = 3; // board pin 8. Looper, Panic or Sustain, picked with Shift + F2
constexpr uint32_t REFACE_SHIFT_TAP_MS = 300;    // a press shorter than this with no key used is a tap
constexpr uint32_t REFACE_SHIFT_DOUBLE_MS = 400; // the second tap within this after the first locks Shift
constexpr uint32_t REFACE_USB_HOLD_MS = 2000;     // Shift + B3 held this long switches the USB port, Device or Host

// ---- Battery on the screen: battery straight to the sense pin (NiMH only, no divider) ------------------------------------------
constexpr int REFACE_BAT_PIN = 14;          // battery + ahead of the boost converter
constexpr int REFACE_BAT_CELLS = 2;         // NiMH AA cells in series
constexpr int REFACE_BAT_NONE_MV = 1500;    // below this no battery is seen and the screen shows --

// ---- OLED, 0.91" SSD1306 128x32 on I2C ---------------------------------------------------------------------------------------
constexpr int REFACE_OLED_SDA_PIN = 43; // TX: the chip's power-on text lands here, the screen ignores it
constexpr int REFACE_OLED_SCL_PIN = 21;

// ---- Joystick and pots. 0 leaves one out: a floating ADC pin would send a stream of changes ------------------------------------
#ifndef REFACE_JOYSTICK
#define REFACE_JOYSTICK 1
#endif
#ifndef REFACE_VELOCITY_POT
#define REFACE_VELOCITY_POT 1
#endif
#ifndef REFACE_CEILING_POT
#define REFACE_CEILING_POT 1
#endif
constexpr int REFACE_JOY_X_PIN = 12;    // one half CC1 (mod). The other CC11 (127 at center down to 0), or CC7 from the ceiling down
constexpr bool REFACE_JOY_X_INVERT = true; // mirrors the X axis: true puts mod on the left as this stick is fitted
constexpr int REFACE_CEILING_POT_PIN = 11; // CC7 at the stick's center when Stick Left is CC7
constexpr int REFACE_JOY_Y_PIN = 13;    // pitch bend, down raises the pitch
constexpr bool REFACE_JOY_Y_INVERT = false;
constexpr int REFACE_JOY_DEAD = 240;     // the stick's rest, in ADC counts each way of center (of 4095)
constexpr uint8_t REFACE_KNOB_CC = 74;  // the velocity knob's CC when switched to CC (Shift + A#3): 74, the usual filter cutoff
constexpr int REFACE_VEL_POT_PIN = 10;  // all the way down leaves velocity alone, all the way up plays every key at 127

// ---- DIN MIDI OUT on RX (GPIO44). It idles high from power on, so a synth hears nothing until real MIDI. TX (GPIO43) would
// carry the chip's power-on text to the synth as junk bytes ------------------------------------------------------------------
constexpr int REFACE_DIN_TX_PIN = 44;

// ---- PCM5102A I2S DAC, SCK tied to GND on the module. Off until fitted: the pins stay untouched and the sound engine runs silent.
// LRCK goes on 48 again (11 is the CC7 ceiling pot).
#ifndef REFACE_DAC
#define REFACE_DAC 0
#endif --------------------------------------------------------------------------
constexpr int REFACE_I2S_BCK_PIN = 45;
constexpr int REFACE_I2S_LRCK_PIN = 48;
constexpr int REFACE_I2S_DIN_PIN = 47;

// ---- Sound engine -----------------------------------------------------------------------------------------------------------
constexpr uint8_t REFACE_SOUND_CHANNELS = 4;
constexpr uint8_t REFACE_SAMPLES_PER_CHANNEL = 16;
constexpr uint32_t REFACE_SAMPLE_RATE = 22050;
constexpr uint32_t REFACE_SAMPLE_MAX_FRAMES = 131072;
constexpr uint32_t REFACE_SAMPLES_TOTAL_KB = 3072;
constexpr uint8_t REFACE_SAMPLE_VOICES_MAX = 6;
constexpr uint8_t REFACE_SYNTH_VOICES_MAX = 8;
constexpr uint16_t REFACE_SAMPLE_OSC_BASE = 226; // 4 channels x 6 voices, the top of AMY's 250 oscillators
constexpr uint16_t REFACE_SAMPLE_PRESET_BASE = 3000;

// ---- The USB Host side this build stands in for -----------------------------------------------------------------------------
// The version is the real USB host module's, set by build_reface.sh from FoxWizard_USB_Host.ino, so Patchling offers no update.
#ifndef REFACE_HOST_FW_VERSION
#define REFACE_HOST_FW_VERSION 13
#endif
