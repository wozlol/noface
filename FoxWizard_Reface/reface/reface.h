#pragma once

// What the main brain's code calls in the keyboard build, and what the reface files share.

#include <stdint.h>
#include <stddef.h>

// Called by FoxWizard_Main.ino under FW_REFACE.
void refaceBegin();                 // start of setup(): keybed, sound engine and Bluetooth side tasks
bool refaceFwButtonLevel();         // the FoxWizard button as digitalRead would give it: LOW while pressed
bool refaceFsBegin();               // the flash area, LittleFS on the "ffat" partition
uint16_t refaceLoopStackUsed();     // deepest the main loop's 8 KB stack has gone, in bytes
void refaceFactoryReset();          // the four sounds and their samples back to how they came
void refaceSysex(uint8_t sourcePort, uint8_t cmd, const uint8_t *payload, uint8_t payloadLen); // SOUND_PROTOCOL.md
bool refaceUsbIsDevice();           // the USB port is a USB MIDI device this run (else a host on the Bluetooth side)

// Between the reface files.
void refaceKeybedStart();
bool refaceKeybedCell(int mk);      // a BK0 panel cell is held
int refaceKeybedRead();             // next MIDI byte from the keys, -1 when none
int refaceKeybedAvailable();
void refaceSoundStart();
void refaceBtStart();
