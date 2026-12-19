# Noface aka Reface Jr

A small battery MIDI keyboard built around the 37-key keybed from a Yamaha PSS-A70, the same mini keybed as the Yamaha reface series, with the FoxWizard MIDI router, looper and Bluetooth MIDI running inside it on one ESP32-S3 board.

Work in progress. It plays, loops and routes on hardware today, and more is coming.

## What It Has

| Part | Does |
|---|---|
| Keybed | 37 keys, C2 to C5, from a Yamaha PSS-A70, with velocity |
| Brain | an ESP32-S3 board (YD-ESP32-S3) running the FoxWizard main firmware and its Bluetooth side together |
| Screen | a small OLED (0.91", SSD1306): looper state, bars, key channel, octave, battery and what each control is doing |
| Buttons | FW (the FoxWizard button), Shift, and a Spare button for Looper, Sustain or Sustain Toggle |
| Joystick | Mod wheel (CC1), Expression (CC11) or Volume (CC7), and pitch bend |
| Knobs | Velocity or filter cutoff (CC74), and a volume ceiling |
| Ports | USB-C (Device, or Host for a USB keyboard or synth), DIN MIDI Out, Bluetooth MIDI |

Shift plus a key reaches octave, key channel, BPM, looper, stutter, arp, echo and Bluetooth controls. The screen shows a guide while Shift is held.

## Patchling

The keyboard shows up in [Patchling](https://woz.lol/fox), the FoxWizard web editor, as a FoxWizard Hella, so routes, arps, looper and presets are all set there.

## Files

| Path | What |
|---|---|
| `FoxWizard_Noface/` | the keyboard build: panel, keybed scan, screen, sound, build and flash scripts. See its README |
| `FoxWizard_Main/` | the FoxWizard main firmware, built with `FW_NOFACE` for this keyboard |
| `FoxWizard_Bluetooth/` | the FoxWizard Bluetooth side, run as a task on the same chip |

## Build and Flash

`FoxWizard_Noface/build_noface.sh` builds it. `FoxWizard_Noface/flash_noface.sh` flashes it over USB with no buttons, and refuses unless the keyboard is the only FoxWizard plugged in.

## FoxWizard

This repo is a branch of [FoxWizard](https://github.com/wozlol/Foxwizard), the MIDI adapter and router from [woz.lol](https://woz.lol).
