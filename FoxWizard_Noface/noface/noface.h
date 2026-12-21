#pragma once

// What the main brain's code calls in the keyboard build, and what the noface files share.

#include <stdint.h>
#include <stddef.h>

// Called by FoxWizard_Main.ino under FW_NOFACE.
void nofaceBegin();                 // start of setup(): keybed, sound engine and Bluetooth side tasks
bool nofaceFwButtonLevel();         // the FoxWizard button as digitalRead would give it: LOW while pressed
bool nofaceFsBegin();               // the flash area, LittleFS on the "ffat" partition
uint16_t nofaceLoopStackUsed();     // deepest the main loop's 8 KB stack has gone, in bytes
void nofaceFactoryReset();          // the four sounds and their samples back to how they came
void nofaceSysex(uint8_t sourcePort, uint8_t cmd, const uint8_t *payload, uint8_t payloadLen); // SOUND_PROTOCOL.md
bool nofaceUsbIsDevice();           // the USB port is a USB MIDI device this run (else a host on the Bluetooth side)

// Between the noface files.
void nofaceKeybedStart();
bool nofaceKeybedCell(int mk);      // a BK0 panel cell is held
int nofaceKeybedRead();             // next MIDI byte from the keys, -1 when none
int nofaceKeybedAvailable();
void nofaceSoundStart();
void nofaceBtStart();
void nofaceOledStart();
bool nofaceBattery(int &mv, int &percent); // false when no battery is seen
void nofaceBatterySample();         // from the keybed task, the one task that reads the ADC
void nofaceKeybedFactoryReset();    // the Spare button back to Looper

// Shift + key actions for the main brain, the mapper's own numbers. FoxWizard_Main.ino checks them against its enums.
enum : uint8_t {
  NOFACE_ACT_LOOPER = 11, NOFACE_ACT_TAP_TEMPO = 12, NOFACE_ACT_LIVE_CHANNEL_STEP = 13, NOFACE_ACT_ARP_DIV_STEP = 14,
  NOFACE_ACT_STUTTER_LENGTH = 15, NOFACE_ACT_ECHO_TOGGLE = 17, NOFACE_ACT_PANIC = 22,
  NOFACE_ACT_BPM = 200, NOFACE_ACT_BARS = 201, // the keyboard's own: a 0 down, 1 up
  NOFACE_ACT_ARP_TOGGLE = 202, // the arp on or off, as the Launchpad's arp square, not saved
  NOFACE_ACT_PRESET = 203,     // the next preset, as the FW button's Preset action
};
enum : uint8_t {
  NOFACE_LOOP_BUTTON = 0, NOFACE_LOOP_PLAY_ARM_REC = 1, NOFACE_LOOP_STOP_CLEAR_UNDO = 2, NOFACE_LOOP_UN_OVERDUB = 10,
  NOFACE_LOOP_RE_OVERDUB = 11, NOFACE_LOOP_DOUBLE = 12, NOFACE_LOOP_HALF = 13, NOFACE_LOOP_NOTE_DELETE = 14,
};
bool nofaceHotkeyPop(uint8_t &type, uint8_t &a, bool &down); // main loop: the next Shift + key action, false when none
void nofaceLedWrite(uint8_t pin, uint8_t level);                 // the main brain's analogWrite to a light, shown on the screen
void nofaceLooperStatus(uint8_t state, bool overdub, bool paused, uint8_t bars); // main loop, every pass. bars 0 is Free
void nofaceMainStatus(uint16_t bpm, uint16_t bpmNow, uint8_t buttonAction, uint8_t preset); // main loop, every pass: the BPM setting, the running tempo, the preset 1-16
void nofaceBluetoothStatus(bool pairing, bool deviceConnected);   // main loop, every pass: adding devices, a phone or computer connected
extern volatile uint32_t nofaceLastUseMs;                        // the last key or button, for the battery sleep
extern volatile bool nofaceSleepNow;                             // the screen task asks the keybed task to sleep the chip
void nofaceBluetoothPaired(const char *name);                    // a Bluetooth MIDI device connected

// What the OLED shows, written by the keybed task.
enum : uint8_t { SHIFT_OFF = 0, SHIFT_HELD, SHIFT_LOCKED };
struct NofacePanel {
  volatile int8_t octave;       // -2 to +2
  volatile uint8_t spare;       // SPARE_* in hotkeys.h
  volatile uint8_t shift;       // SHIFT_*
  volatile uint8_t lastKey;     // the last Shift + key, index into NOFACE_HOTKEYS, 0xFF none
  volatile uint32_t lastAtMs;
  volatile uint32_t changes;    // counts up on every change, so the OLED redraws only then
  volatile bool spareDirty;     // the Spare button's job or Stick Left changed and is not saved yet
  volatile uint8_t stickLeft;   // STICK_* in hotkeys.h
  volatile uint16_t velPot, ceilingPot, joyX, joyY; // raw 0-4095, for the panel readout
  volatile int16_t batteryMv;   // -1 until read
  volatile uint8_t oledAddress; // 0 while no screen answers
  volatile uint8_t ledOut, ledUsb, ledIn; // the main brain's three lights, its own levels (0 off)
  volatile uint8_t loopState;   // the main brain's LS_*: 0 none, 1 armed, 2 recording, 3 playing, 4 stopped
  volatile bool loopOverdub, loopPaused;
  volatile uint8_t loopBars;    // the loop's length, or the next take's with no loop. 0 Free
  volatile uint8_t stickWhat;   // STICK_SHOW_*, what the stick sent last
  volatile uint16_t bpm;
  volatile uint16_t bpmNow; // the running tempo, Tap and an outside clock included, as Patchling's clock line shows it
  volatile uint8_t fwAction;    // the main brain's Button Action, BTN_*
  volatile int8_t liveChannel;  // as nofaceShowLiveChannel gives it
  volatile bool sustainOn;      // the Spare button's Sustain Toggle is down
  volatile uint8_t keyChannel;  // 0-15, the channel the keys send on, Shift + C#2 and D#2, saved
  volatile int16_t stickValue;
  volatile uint8_t guidePage;   // 0-2, the Guide page shown while Shift is on
  volatile uint8_t usbSwitching; // 0, 1 restarting as Device, 2 restarting as Host
  volatile bool usbHolding;     // Shift + C5 is down, the USB switch is counting
  volatile uint16_t analogBar;  // 0-1000, how far across the stick or knob on screen is
  volatile uint8_t ceiling127;  // the ceiling knob, 0-127, held steady
  volatile uint8_t knobMode;    // KNOB_*, the velocity knob's job, Shift + A#3, saved
  volatile uint8_t ccOnUnused;  // not used, kept so the field order stays
  volatile uint8_t lastNote;    // the last note the keys played, 0xFF none yet, bottom left of the screen
  volatile bool pairing;        // the Bluetooth side is adding devices: Pairing... on the screen
  volatile uint32_t pairedAtMs; // when a device connected, its name shows until a note is played after it, 0 none
  char pairedName[17];          // that device's name
  volatile bool pedalDown;      // the last CC64 the keys sent was down, the dot after the word Sustain
  volatile bool drum;           // Shift + C#3: the keys send on channel 10, not saved
  volatile uint8_t preset;      // 1-16, the live preset
  volatile uint32_t noteAtMs;   // when lastNote was played
  volatile uint32_t lineClearedAtMs; // a stick back at rest or pairing starting: a button or paired name from before no longer shows
};
constexpr uint8_t NOFACE_SHOW_FW = 40, NOFACE_SHOW_SPARE = 41, NOFACE_SHOW_STICK = 42, NOFACE_SHOW_LIVE_CH = 43; // lastKey values past the 37 keys
enum : uint8_t { STICK_SHOW_MOD = 0, STICK_SHOW_EXP, STICK_SHOW_VOL, STICK_SHOW_BEND, STICK_SHOW_VEL, STICK_SHOW_KNOB_CC,
                 STICK_SHOW_CEILING, STICK_SHOW_COUNT };
enum : uint8_t { KNOB_VELOCITY = 0, KNOB_CC };
extern NofacePanel nofacePanel;
inline uint8_t nofaceKeyCh() { return nofacePanel.drum ? 9 : (nofacePanel.keyChannel & 0x0F); } // the channel the keys send on now
