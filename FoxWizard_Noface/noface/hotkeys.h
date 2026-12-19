#pragma once

// Shift + key: what each of the 37 keys does while Shift is on. Index 0 is C2, 36 is C5.
// C2-B2 play and setup, C3-A3 Stutter (1 bar on the left, down to 1/32), C4-C5 Looper (the Launchpad side column's order). The rest send CCs.

#include <stdint.h>
#include "noface.h"

enum : uint8_t {
  HK_NONE = 0,
  HK_MAIN,        // a main brain action: type and a as the mapper's
  HK_OCT_DOWN,    // the keys an octave down, to -2
  HK_OCT_UP,      // the keys an octave up, to +2
  HK_SPARE_NEXT,  // the Spare button's job: Looper, Panic, Sustain
  HK_BLUETOOTH,   // the Bluetooth button: tap adds devices, hold switches the radio, 10 s forgets
  HK_STICK_LEFT,  // the stick's CC11 or CC7 side
  HK_GUIDE,       // the next Guide page
  HK_KEY_CH_DOWN, // the channel the keys send on, as a keyboard's own MIDI channel, 1 to 16 round
  HK_KEY_CH_UP,
  HK_KNOB_MODE,   // the velocity knob: velocity or CC74
  HK_USB_ROLE,    // held 2 s: the USB port Device or Host, then a restart
  HK_CC,          // a CC toggle on the key channel: type is its bit in ccOn, a the CC number
};

struct NofaceHotkey { uint8_t kind, type, a; const char *name; };

static const NofaceHotkey NOFACE_HOTKEYS[37] = {
  // C2 octave: play and setup
  {HK_OCT_DOWN, 0, 0, "Octave Down"},                               // C2
  {HK_KEY_CH_DOWN, 0, 0, "Key Ch Down"},                            // C#2
  {HK_OCT_UP, 0, 0, "Octave Up"},                                   // D2
  {HK_KEY_CH_UP, 0, 0, "Key Ch Up"},                                // D#2
  {HK_MAIN, NOFACE_ACT_PANIC, 0, "Panic"},                          // E2
  {HK_SPARE_NEXT, 0, 0, "Spare Button"},                            // F2
  {HK_STICK_LEFT, 0, 0, "Stick Right"},                             // F#2
  {HK_MAIN, NOFACE_ACT_ECHO_TOGGLE, 0, "Echo On/Off"},              // G2
  {HK_MAIN, NOFACE_ACT_ARP_DIV_STEP, 0, "Arp Slower"},              // G#2
  {HK_MAIN, NOFACE_ACT_TAP_TEMPO, 0, "Tap Tempo"},                  // A2
  {HK_MAIN, NOFACE_ACT_ARP_DIV_STEP, 1, "Arp Faster"},              // A#2
  {HK_BLUETOOTH, 0, 0, "Bluetooth"},                                // B2
  // C3 octave: Stutter while held
  {HK_MAIN, NOFACE_ACT_STUTTER_LENGTH, 3, "Stutter 1 Bar"},         // C3
  {HK_MAIN, NOFACE_ACT_BPM, 0, "BPM Down"},    // C#3
  {HK_MAIN, NOFACE_ACT_STUTTER_LENGTH, 2, "Stutter 1/2 Bar"},       // D3
  {HK_MAIN, NOFACE_ACT_BPM, 1, "BPM Up"},      // D#3
  {HK_MAIN, NOFACE_ACT_STUTTER_LENGTH, 1, "Stutter 1/4 Bar"},       // E3
  {HK_MAIN, NOFACE_ACT_STUTTER_LENGTH, 0, "Stutter 1/8 Bar"},       // F3
  {HK_MAIN, NOFACE_ACT_BARS, 0, "Bars Down"},  // F#3
  {HK_MAIN, NOFACE_ACT_STUTTER_LENGTH, 6, "Stutter 1/16 Bar"},      // G3
  {HK_MAIN, NOFACE_ACT_BARS, 1, "Bars Up"},    // G#3
  {HK_MAIN, NOFACE_ACT_STUTTER_LENGTH, 7, "Stutter 1/32 Bar"},      // A3
  {HK_KNOB_MODE, 0, 0, "Knob"},                                      // A#3
  {HK_CC, 0, 65, "CC65 Portamento"},                                 // B3
  // C4 octave: Looper
  {HK_MAIN, NOFACE_ACT_LOOPER, NOFACE_LOOP_PLAY_ARM_REC, "Play/Arm/Rec"},       // C4
  {HK_CC, 1, 66, "CC66 Sostenuto"},                                            // C#4
  {HK_MAIN, NOFACE_ACT_LOOPER, NOFACE_LOOP_STOP_CLEAR_UNDO, "Stop/Clear/Undo"}, // D4
  {HK_CC, 2, 67, "CC67 Soft"},                                                 // D#4
  {HK_MAIN, NOFACE_ACT_LOOPER, NOFACE_LOOP_UN_OVERDUB, "Layer Undo"},          // E4
  {HK_MAIN, NOFACE_ACT_LOOPER, NOFACE_LOOP_RE_OVERDUB, "Layer Redo"},          // F4
  {HK_CC, 3, 68, "CC68 Legato"},                                               // F#4
  {HK_CC, 4, 80, "CC80"},                                                      // G4
  {HK_CC, 5, 81, "CC81"},                                                      // G#4
  {HK_CC, 6, 82, "CC82"},                                                      // A4
  {HK_CC, 7, 83, "CC83"},                                                      // A#4
  {HK_MAIN, NOFACE_ACT_LOOPER, NOFACE_LOOP_NOTE_DELETE, "Note Delete"},        // B4
  {HK_USB_ROLE, 0, 0, "Hold: USB Port"},                                       // C5
};

// The Guide while Shift is on, one page per octave, C5 turns the page. Each page lists its keys in order from its first key.
static const char *const NOFACE_GUIDE[3][3] = {
  {"C2 Oct- Ch- Oct+ Ch+", "Panic Spare Stick Echo", "Arp- Tap Arp+ BT"},
  {"C3 St1 Bpm- St1/2 Bpm+", "St1/4 St1/8 Bar- St1/16", "Bar+ St1/32 Knob Porta"},
  {"C4 Play Sost Stop Soft", "Undo Redo Leg CC80 81", "82 83 Del C5 Next/USB"},
};

enum : uint8_t { SPARE_LOOPER = 0, SPARE_SUSTAIN, SPARE_SUSTAIN_TOGGLE, SPARE_COUNT };
static const char *const NOFACE_SPARE_NAMES[SPARE_COUNT] = {"Looper", "Sustain", "Sustain Toggle"};
enum : uint8_t { STICK_CC11 = 0, STICK_CC7, STICK_COUNT };
static const char *const NOFACE_STICK_NAMES[STICK_COUNT] = {"CC11 Exp", "CC7 Vol"};
