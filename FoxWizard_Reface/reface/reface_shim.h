#pragma once

// The RP2040 names FoxWizard_Main.ino uses, built on the ESP32 core. Shared by reface_platform.h (the sketch) and reface_core.cpp
// (where they are defined), so both see one definition of each class.

#include <Arduino.h>
#include "esp_random.h"

#include "reface_pipe.h"
template <typename T> using RefaceType = T;
#define REFACE_PSRAM(type, name) RefaceType<type> &name = refacePsram<type>()

struct RefaceRp2040 {
  void wdt_begin(uint32_t ms);
  void wdt_reset();
  void reboot();
  uint32_t hwrand32() { return esp_random(); }
  uint32_t getFreeHeap() { return ESP.getFreeHeap(); }
};
extern RefaceRp2040 rp2040;

// The watchdog's scratch registers keep where the loop was across a restart. Here they are RTC memory that a restart keeps.
struct RefaceWatchdogHw {
  volatile uint32_t *scratch;
};
extern RefaceWatchdogHw *const watchdog_hw;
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
  RefacePipe &pipe() { return host_ ? reface_host_pipe_main() : reface_bt_pipe_main(); }
  bool host_;
};

// TRS/DIN: input is the keybed, output is DIN MIDI OUT on GPIO43.
class RefaceDin {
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
extern RefaceDin refaceDin;

// USB: the ESP32 core's own TinyUSB and its USBMIDI class register the MIDI interface. The sketch's raw tud_midi calls then work
// as they are. On a run where the port is a host they do nothing.
class RefaceUsbDevice {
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
extern RefaceUsbDevice TinyUSBDevice;

class Adafruit_USBD_MIDI {
 public:
  void setStringDescriptor(const char *s) { name_ = s; }
  bool begin();
 private:
  const char *name_ = "FoxWizard";
};

uint32_t reface_tud_write_n(uint8_t itf, const uint8_t packets[], uint32_t n);
uint32_t reface_tud_read_n(uint8_t packets[], uint32_t n);
