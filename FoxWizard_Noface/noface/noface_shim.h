#pragma once

// The RP2040 names FoxWizard_Main.ino uses, built on the ESP32 core. Shared by noface_platform.h (the sketch) and noface_core.cpp
// (where they are defined), so both see one definition of each class.

#include <Arduino.h>
#include "esp_random.h"

#include "noface_pipe.h"
template <typename T> using NofaceType = T;
#define NOFACE_PSRAM(type, name) NofaceType<type> &name = nofacePsram<type>()

struct NofaceRp2040 {
  void wdt_begin(uint32_t ms);
  void wdt_reset();
  void reboot();
  uint32_t hwrand32() { return esp_random(); }
  uint32_t getFreeHeap() { return ESP.getFreeHeap(); }
};
extern NofaceRp2040 rp2040;

// The watchdog's scratch registers keep where the loop was across a restart. Here they are RTC memory that a restart keeps.
struct NofaceWatchdogHw {
  volatile uint32_t *scratch;
};
extern NofaceWatchdogHw *const watchdog_hw;
bool watchdog_enable_caused_reboot();

// The main brain's two PIO serial links. Which link it is comes from its TX pin: PIN_LINK_TX (27) is the USB Host side, anything
// else the Bluetooth side.
class SerialPIO {
 public:
  SerialPIO(int tx, int rx, size_t) : host_(tx == 27) { (void)rx; }
  void begin(uint32_t) {}
  int available() { return pipe().available(); }
  int read() { return pipe().read(); }
  int availableForWrite() { return pipe().availableForWrite(); }
  size_t write(uint8_t b) { return pipe().write(b); }
  size_t write(const uint8_t *p, size_t n) { return pipe().write(p, n); }
  void flush() {}

 private:
  NofacePipe &pipe() { return host_ ? noface_host_pipe_main() : noface_bt_pipe_main(); }
  bool host_;
};

// TRS/DIN: input is the keybed, output is DIN MIDI OUT on GPIO44.
class NofaceDin {
 public:
  void setTX(int) {}
  void setRX(int) {}
  void setFIFOSize(size_t) {}
  void begin(uint32_t baud);
  int available();
  int read();
  int availableForWrite();
  size_t write(uint8_t b);
  size_t write(const uint8_t *p, size_t n);
};
extern NofaceDin nofaceDin;

// USB: the ESP32 core's own TinyUSB and its USBMIDI class register the MIDI interface. The sketch's raw tud_midi calls then work
// as they are. On a run where the port is a host they do nothing.
class NofaceUsbDevice {
 public:
  void setManufacturerDescriptor(const char *s) { maker_ = s; }
  void setProductDescriptor(const char *s) { product_ = s; }
  bool isInitialized() { return false; }
  bool begin(uint8_t) { return true; }
  bool mounted();
  void detach() {}
  void attach() {}
  void task() {}
  const char *maker_ = "woz.lol";
  const char *product_ = "FoxWizard";
};
extern NofaceUsbDevice TinyUSBDevice;

class Adafruit_USBD_MIDI {
 public:
  void setStringDescriptor(const char *s) { name_ = s; }
  bool begin();
 private:
  const char *name_ = "FoxWizard";
};

uint32_t noface_tud_write_n(uint8_t itf, const uint8_t packets[], uint32_t n);
uint32_t noface_tud_read_n(uint8_t packets[], uint32_t n);
