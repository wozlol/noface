#pragma once

// Lets FoxWizard_Main.ino build for the keyboard's ESP32-S3 with as few changes as it can. Each RP2040 name the sketch uses is given
// here on top of the ESP32 core. Included only by the main brain's sketch, in place of its RP2040 includes.

#include <Arduino.h>
#include <EEPROM.h>
#include <Update.h>
#include <LittleFS.h>
#include <USB.h>
#include <USBMIDI.h>
#include "tusb.h"
#include "esp_timer.h"
#include "esp_random.h"

#include "noface.h"
#include "noface_config.h"
#include "noface_pipe.h"

// EEPROM: the ESP32 core has the same buffer under another name.
#define getConstDataPtr getDataPtr

inline uint64_t time_us_64() { return (uint64_t)esp_timer_get_time(); }
inline void gpio_pull_up(int) {} // the links are in memory, there is no line to hold idle

// The keyboard has no activity lights.
#define analogWrite(pin, level) nofaceLedWrite((pin), (level)) // the three lights go to the screen, no pin is touched

#include "noface_shim.h"

#define Serial1 nofaceDin
#define tud_midi_n_packet_write_n noface_tud_write_n
#define tud_midi_packet_read_n noface_tud_read_n
