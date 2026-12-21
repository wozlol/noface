#pragma once

// Pins and switches of the keyboard build. The board is the YD-ESP32-S3
// N16R8 (16 MB flash, 8 MB octal PSRAM).

#include <stdint.h>

// ---- Keybed matrix, confirmed on hardware with the matrix bring-up sketch ----------------------------------------
// Strobes drive LOW, sense lines pull up. 37 keys on slots 5-41 (slot = bk * 6 + position), slot 5 is C2 (MIDI 36).
static const int NOFACE_BK_PINS[7] = {38, 39, 40, 41, 42, 2, 1};
static const int NOFACE_MK_PINS[12] = {9, 46, 3, 8, 18, 17, 16, 15, 7, 6, 5, 4};
constexpr int NOFACE_KEY_SLOT_OFFSET = 5;
constexpr int NOFACE_LOWEST_NOTE = 36;
constexpr uint32_t NOFACE_STROBE_SETTLE_US = 50; // the bring-up sketch's value
constexpr float NOFACE_VEL_CALIBRATION = 478.0f; // MIDI = this - 100 * log10(microseconds between the two contacts)
constexpr uint32_t NOFACE_VEL_SLOWEST_US = 60000;
constexpr uint8_t NOFACE_KEY_CHANNEL = 0;        // MIDI channel 1

// ---- Panel buttons, each in a free BK0 cell: one leg to board pin 38, the other to a 1N4148's black band, its plain end to the
// sense pin. The value is the MK index, board pin in the comment. -1 leaves a button out.
constexpr int NOFACE_CELL_FW = 0;    // board pin 9. The FoxWizard button, Button Action in Patchling
constexpr int NOFACE_CELL_SHIFT = 3; // board pin 8. Held: Shift. Two taps: Shift stays on until the next press
constexpr int NOFACE_CELL_SPARE = 2; // board pin 3. Looper, Panic or Sustain, picked with Shift + F2
constexpr uint32_t NOFACE_SHIFT_TAP_MS = 300;    // a press shorter than this with no key used is a tap
constexpr uint32_t NOFACE_SHIFT_DOUBLE_MS = 400; // the second tap within this after the first locks Shift
constexpr uint32_t NOFACE_USB_HOLD_MS = 2000;     // Shift + B3 held this long switches the USB port, Device or Host

// ---- Battery on the screen: battery straight to the sense pin (NiMH only, no divider) ------------------------------------------
constexpr int NOFACE_BAT_PIN = 14;          // battery + ahead of the boost converter
constexpr int NOFACE_BAT_CELLS = 2;         // NiMH AA cells in series
constexpr uint32_t NOFACE_SLEEP_MS = 5UL * 60 * 1000; // on battery, this long with no key or button and the keyboard sleeps until a key or button wakes it
constexpr int NOFACE_BAT_NONE_MV = 1500;    // below this no battery is seen and the screen shows --

// ---- OLED, 0.91" SSD1306 128x32 on I2C ---------------------------------------------------------------------------------------
constexpr int NOFACE_OLED_SDA_PIN = 43; // TX: the chip's power-on text lands here, the screen ignores it
constexpr int NOFACE_OLED_SCL_PIN = 21;

// ---- Joystick and pots. 0 leaves one out: a floating ADC pin would send a stream of changes ------------------------------------
#ifndef NOFACE_JOYSTICK
#define NOFACE_JOYSTICK 1
#endif
#ifndef NOFACE_VELOCITY_POT
#define NOFACE_VELOCITY_POT 1
#endif
#ifndef NOFACE_CEILING_POT
#define NOFACE_CEILING_POT 1
#endif
constexpr int NOFACE_JOY_X_PIN = 12;    // one half CC1 (mod). The other CC11 (127 at center down to 0), or CC7 from the ceiling down
constexpr bool NOFACE_JOY_X_INVERT = true; // mirrors the X axis: true puts mod on the left as this stick is fitted
constexpr int NOFACE_CEILING_POT_PIN = 11; // CC7 at the stick's center when Stick Left is CC7
constexpr int NOFACE_JOY_Y_PIN = 13;    // pitch bend, down raises the pitch
constexpr bool NOFACE_JOY_Y_INVERT = false;
constexpr int NOFACE_JOY_DEAD = 240;     // the stick's rest, in ADC counts each way of center (of 4095)
// Each side of the mod and Exp or Vol axis: its first part does nothing, the rest is stretched so it still reaches its end, in
// 4095ths of that side. Seen on hardware: back from the Vol side the stick rested 50 counts past the dead zone and sent 122.
constexpr int NOFACE_JOY_X_TRIM = 400;
// How far the stick really reaches, as a share of the way from the dead zone to the ADC's end, in thousandths. Seen on hardware:
// pitch bend topped out at 4800 of 8191 (586), mod at 80 of 127 (630). The lowest is the cutoff, so every side reaches full,
// and the stick past it stays at full.
constexpr int NOFACE_JOY_REACH = 586;
// Pitch bend reached 7000 of 8191 with that, so up and down count full at 586 x 7000 / 8191.
constexpr int NOFACE_JOY_REACH_Y = 501;
constexpr uint8_t NOFACE_KNOB_CC = 74;  // the velocity knob's CC when switched to CC (Shift + A#3): 74, the usual filter cutoff
constexpr int NOFACE_VEL_POT_PIN = 10;  // all the way down leaves velocity alone, all the way up plays every key at 127

// ---- DIN MIDI OUT on RX (GPIO44). It idles high from power on, so a synth hears nothing until real MIDI. TX (GPIO43) would
// carry the chip's power-on text to the synth as junk bytes ------------------------------------------------------------------
constexpr int NOFACE_DIN_TX_PIN = 44;

// ---- PCM5102A I2S DAC, SCK tied to GND on the module. Off until fitted: the pins stay untouched and the sound engine sleeps.
// A PCM5102A never answers the chip, so it cannot be found by itself: set this to 1 when one is wired.
// LRCK goes on 48 again (11 is the CC7 ceiling pot).
// ---- The keyboard's own build number, apart from FoxWizard's version: one more for every build that goes on the keyboard. It
// ends the long name the unit gives Patchling, and shows at the bottom right of the first Shift Guide page.
#define NOFACE_BUILD "3"

#ifndef NOFACE_DAC
#define NOFACE_DAC 0
#endif --------------------------------------------------------------------------
constexpr int NOFACE_I2S_BCK_PIN = 45;
constexpr int NOFACE_I2S_LRCK_PIN = 48;
constexpr int NOFACE_I2S_DIN_PIN = 47;

// ---- Sound engine -----------------------------------------------------------------------------------------------------------
constexpr uint8_t NOFACE_SOUND_CHANNELS = 4;
constexpr uint8_t NOFACE_SAMPLES_PER_CHANNEL = 16;
constexpr uint32_t NOFACE_SAMPLE_RATE = 22050;
constexpr uint32_t NOFACE_SAMPLE_MAX_FRAMES = 131072;
constexpr uint32_t NOFACE_SAMPLES_TOTAL_KB = 3072;
constexpr uint8_t NOFACE_SAMPLE_VOICES_MAX = 6;
constexpr uint8_t NOFACE_SYNTH_VOICES_MAX = 8;
constexpr uint16_t NOFACE_SAMPLE_OSC_BASE = 226; // 4 channels x 6 voices, the top of AMY's 250 oscillators
constexpr uint16_t NOFACE_SAMPLE_PRESET_BASE = 3000;

// ---- The USB Host side this build stands in for -----------------------------------------------------------------------------
// The version is the real USB host module's, set by build_noface.sh from FoxWizard_USB_Host.ino, so Patchling offers no update.
#ifndef NOFACE_HOST_FW_VERSION
#define NOFACE_HOST_FW_VERSION 13
#endif
