# FoxWizard Keyboard Build

The FoxWizard router, Bluetooth side and a 4 channel sound engine on one ESP32-S3 inside the Yamaha keyboard in `~/Projects/reface_jr`. Private branch `reface`, never pushed. Patchling sees a Hella.

## How It Fits

| Hella part | In the keyboard |
|---|---|
| Main brain (`FoxWizard_Main.ino`, RP2040) | the same sketch, built for ESP32-S3 with `FW_REFACE`, on core 1 |
| Bluetooth side (`FoxWizard_Bluetooth.ino`) | the same sketch in `namespace bt`, its own task on core 0 |
| Link to the Bluetooth side | in-memory rings (`reface/reface_pipe.h`) |
| USB Host side | `reface/sound.cpp`: reports Sound 1 to Sound 4 on USB Host 1-4 and plays them with AMY |
| TRS/DIN In | the keybed, channel 1, notes C2 to C5 |
| TRS/DIN Out | DIN MIDI OUT on GPIO43 |
| USB Device | the USB port while USB Port is Device |
| Bluetooth-side USB port, 2 USB devices | the same USB port while USB Port is Host |
| Front button | the FW button cell in the keybed matrix |
| Bluetooth button | Shift + B2 |
| Activity lights, Bluetooth light | none. A 0.91" OLED shows Shift, the octave, the Spare button's job and each Shift + key |

## Behavior That Differs From A Hella

| Item | Keyboard |
|---|---|
| USB Port when new and after Factory Reset | Device, so a computer reaches it over USB. On Host, Patchling connects over Bluetooth |
| Changing USB Port | the whole keyboard restarts |
| Firmware Update in Patchling | refused for the main brain and both sides. Flash the build by hand |
| Factory Reset | also returns Sound 1-4 to the factory table, deletes every sample and sets the Spare button to Looper |
| Sleep with the radio off | never |
| USB Host 5-7 | free for BLE Hosts and the 2 USB devices, as on a Hella |

## Tasks

| Task | Core | Priority | Job |
|---|---|---|---|
| loopTask | 1 | 1 | main brain `setup()` and `loop()`, watched by the task watchdog at 4 s |
| keybed | 1 | 2 | scan, about 0.45 ms, then sleeps 1 ms |
| oled | 0 | 1 | redraws on a change, saves the Spare button's job, battery light every 10 s |
| bt | 0 | 5 | Bluetooth side `setup()` and `loop()` |
| sound | 0 | 4 | link to the main brain, AMY render, I2S write, sample loads |

## Memory

| Item | Where |
|---|---|
| Looper, note stacks, stutter history, echo engine, pending table, Bluetooth peers, link rings | PSRAM (`REFACE_PSRAM`, `refacePsram`) |
| AMY events, oscillators, synth state, delay lines, samples, SysEx | PSRAM, AMYboard's caps |
| AMY render blocks | internal |
| Static internal RAM | 166,264 of 327,680 bytes |
| App | 1,341,959 of 3,145,728 bytes |

## Sound Engine

Spec and SysEx: `SOUND_PROTOCOL.md`. Patchling shows the Sound row only for a unit that answers SOUND_GET (`mmm_web_interface/js/sound.js`).

| Item | Value |
|---|---|
| AMY | 1.2.171, 44,100 Hz, no AMY render thread, no failsafe, output doubled to undo AMY's ESP32 -6 dB (Loopanini) |
| Bus per Sound | bus n-1. Chorus 0.6, Reverb 0.25 (liveness 0.85), Echo 0.2 at 375 ms, feedback 0.3 |
| Sample voices | oscillators 226-249, 6 per Sound |
| Sample presets | 3000 + Sound x 16 + index |
| Files | `/snd/cS_II.pcm` on LittleFS (`ffat` partition), 32 byte header `RFS1` |
| Settings | NVS `rfsnd` / `cfg` |

## Panel

| Button | Board pin | Job |
|---|---|---|
| FW | 9 | the FoxWizard button, Button Action in Patchling |
| Shift | 3 | held: Shift. Two taps: Shift locked until the next press |
| Spare | 8 | Looper (one-button looper), Panic or Sustain (CC64 on channel 1). Shift + F2 steps through them, saved |

Each button: one leg to board pin 38, the other to a 1N4148's black band, its plain end to the sense pin. OLED: SSD1306 128x32, SDA to RX (GPIO 44), SCL to 21 (GPIO 21), 3V3. DIN MIDI OUT is on TX (GPIO 43). Battery light: the board RGB light on 48 (GPIO 48), green, yellow under 40%, red under 15%, a third of full brightness, from NiMH cells straight to 14 (GPIO 14). DAC (`REFACE_DAC` 0 until fitted, pins untouched): BCK 45, DIN 47, LRCK to pick.

## Shift + Key

| Key | Action | Key | Action |
|---|---|---|---|
| C2 | Octave Down, to -2 | C3 | Stutter 4 Bars, while held |
| C#2 | Live Ch Down | D3 | Stutter 2 Bars |
| D2 | Octave Up, to +2 | E3 | Stutter 1 Bar |
| D#2 | Live Ch Up | F3 | Stutter 1/2 Bar |
| E2 | Panic | G3 | Stutter 1/4 Bar |
| F2 | Spare Button job | A3 | Stutter 1/8 Bar |
| F#2 | Stick Right: CC11 or CC7 (center is the ceiling pot), the side opposite mod | | |
| G2 | Echo On/Off | C4 | Looper Play/Arm/Rec |
| G#2 | Arp Slower | D4 | Looper Stop/Clear/Undo |
| A2 | Tap Tempo | E4 | Layer Undo |
| A#2 | Arp Faster | F4 | Layer Redo |
| B2 | Bluetooth button: tap, hold, 10 s | G4 | Loop Half |
| | | A4 | Loop Double |
| | | B4 | Note Delete, while held |
| | | C5 | Looper Button |

Live Ch and Arp act on every route whose input takes TRS/DIN In channel 1. The table is `reface/hotkeys.h`. The octave starts at 0 every power on.

## Switches (`reface/reface_config.h`)

| Switch | Default | Effect |
|---|---|---|
| `REFACE_JOYSTICK` | 0 | 1 sends CC1, CC11 and Pitch Bend from the stick on GPIO12 and 13 |
| `REFACE_VELOCITY_POT` | 0 | 1 lifts velocity toward 127 by the pot on GPIO10 |
| `REFACE_CELL_*` | FW 0, Shift 2, Spare 3 | MK index of each BK0 button cell, -1 leaves it out |

## Build

| Step | Command |
|---|---|
| Build | `FoxWizard_Reface/build_reface.sh` (sandbox off) |
| Output | `~/Projects/reface_jr/build/out/FoxWizard_Reface.ino.merged.bin` |
| Flash | `FoxWizard_Reface/flash_reface.sh`, no buttons: the keyboard restarts into USB download mode on SysEx 0x5B, then the bootloader, partitions and app are written. Settings, routes and samples stay. A first flash, or a keyboard that does not answer, needs BOOT held while tapping RST |
| Readout | `~/Projects/reface_jr/build/reface_tool panel`: screen address, battery mV, pots and stick |
| Libraries | arduino-esp32 3.3.10, NimBLE-Arduino 2.3.7, AMY Synthesizer 1.2.171, U8g2 2.34.22 |
| Board | ESP32S3 Dev Module, USB-OTG (TinyUSB), CDC On Boot Disabled, 16MB, OPI PSRAM, 16M Flash (3MB APP/9.9MB FATFS), Debug None |

The script copies `FoxWizard_Main.ino` in as the sketch, runs Arduino's preprocess on `FoxWizard_Bluetooth.ino` for its prototypes and wraps it in `namespace bt` as `src/bt/bt_side.cpp`. Every change to the shared sketches is under `#ifdef FW_REFACE`. The RP2040 main build is byte for byte the same as before.

## Hooks In The Shared Sketches

| Sketch | Hook |
|---|---|
| `FoxWizard_Main.ino` | includes, stack readout, hard fault handler, flash area mount, firmware update refused, Factory Reset, sound SysEx in `default:`, button read, pins at setup, `REFACE_PSRAM` tables |
| `FoxWizard_Bluetooth.ino` | link in memory, button cell, no light, USB Port new is Device, no USB device of its own, update refused, no sleep, peers in PSRAM |
