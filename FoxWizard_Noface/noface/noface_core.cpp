// The keyboard build's glue: the in-memory links, the RP2040 names the main brain's sketch uses, DIN OUT, the USB device and the
// tasks that run beside the main brain's loop.
//
// Tasks:
//   core 1  loopTask   the main brain's setup() and loop(), unchanged, the clock and the arps
//   core 1  keybed     scans the keys, priority above the loop, sleeps 1 ms between scans
//   core 0  sound      the stand-in USB Host side and AMY, paced by the I2S DAC
//   core 0  bt         the Bluetooth side's setup() and loop(), NimBLE's own tasks also run on core 0

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <USB.h>
#include <USBMIDI.h>
#include "tusb.h"
#include "esp_task_wdt.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "noface.h"
#include "noface_config.h"
#include "noface_pipe.h"
#include "noface_shim.h"

// ---- Links --------------------------------------------------------------------------------------------------------------
static NofacePipeRing &mainToHost = nofacePsram<NofacePipeRing>(), &hostToMain = nofacePsram<NofacePipeRing>(),
                      &mainToBt = nofacePsram<NofacePipeRing>(), &btToMain = nofacePsram<NofacePipeRing>();
static NofacePipe hostMain(hostToMain, mainToHost), hostFar(mainToHost, hostToMain);
static NofacePipe btMain(btToMain, mainToBt), btFar(mainToBt, btToMain);
NofacePipe &noface_host_pipe_main() { return hostMain; }
NofacePipe &noface_host_pipe_far() { return hostFar; }
NofacePipe &noface_bt_pipe_main() { return btMain; }
NofacePipe &noface_bt_pipe() { return btFar; }

// ---- RP2040 names -------------------------------------------------------------------------------------------------------
NofaceRp2040 rp2040;

// Only the main loop is watched. The idle tasks are not: core 0 can be busy with sound and Bluetooth for long stretches.
void NofaceRp2040::wdt_begin(uint32_t ms) {
  esp_task_wdt_config_t cfg = {};
  cfg.timeout_ms = ms;
  cfg.idle_core_mask = 0;
  cfg.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&cfg) != ESP_OK) esp_task_wdt_init(&cfg);
  esp_task_wdt_add(nullptr);
}
void NofaceRp2040::wdt_reset() { esp_task_wdt_reset(); }
void NofaceRp2040::reboot() { ESP.restart(); }

RTC_NOINIT_ATTR static uint32_t watchdogScratch[8];
static NofaceWatchdogHw watchdogHw = {watchdogScratch};
NofaceWatchdogHw *const watchdog_hw = &watchdogHw;

bool watchdog_enable_caused_reboot() {
  const esp_reset_reason_t r = esp_reset_reason();
  return r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT || r == ESP_RST_PANIC;
}

static TaskHandle_t loopTaskHandle = nullptr;
uint16_t nofaceLoopStackUsed() {
  if (!loopTaskHandle) return 0;
  const uint32_t size = getArduinoLoopTaskStackSize();
  const uint32_t unused = uxTaskGetStackHighWaterMark(loopTaskHandle); // bytes on ESP-IDF
  return (uint16_t)(size > unused ? size - unused : 0);
}

bool nofaceFsBegin() { return LittleFS.begin(true, "/littlefs", 10, "ffat"); }

// ---- USB port role --------------------------------------------------------------------------------------------------------
// Saved by the Bluetooth side's code ("fwbt", "usbrole": 0 host, 1 device). The keyboard comes as a device, so a computer and
// Patchling reach it over USB from the start. Patchling's USB Port setting changes it, then the whole keyboard restarts.
static int8_t usbRole = -1;
bool nofaceUsbIsDevice() {
  if (usbRole < 0) {
    Preferences p;
    p.begin("fwbt", true);
    usbRole = (int8_t)p.getUChar("usbrole", 1);
    p.end();
  }
  return usbRole == 1;
}

// ---- DIN: keys in, DIN MIDI OUT out ---------------------------------------------------------------------------------------
NofaceDin nofaceDin;

void NofaceDin::begin(uint32_t baud) {
  Serial1.setTxBufferSize(1024);
  Serial1.begin(baud, SERIAL_8N1, -1, NOFACE_DIN_TX_PIN);
}
int NofaceDin::available() { return nofaceKeybedAvailable(); }
int NofaceDin::read() { return nofaceKeybedRead(); }
int NofaceDin::availableForWrite() { return Serial1.availableForWrite(); }
size_t NofaceDin::write(uint8_t b) { return Serial1.write(b); }
size_t NofaceDin::write(const uint8_t *p, size_t n) { return Serial1.write(p, n); }

// ---- USB MIDI device ------------------------------------------------------------------------------------------------------
NofaceUsbDevice TinyUSBDevice;

static bool usbStarted = false;
static USBMIDI *usbMidi = nullptr;

bool NofaceUsbDevice::mounted() { return usbStarted && (bool)USB; }


bool Adafruit_USBD_MIDI::begin() {
  if (usbStarted || !nofaceUsbIsDevice()) return false;
  USB.manufacturerName(TinyUSBDevice.maker_);
  USB.productName(TinyUSBDevice.product_);
  usbMidi = new USBMIDI(name_);
  usbMidi->begin();
  usbStarted = USB.begin();
  // After a restart that was not a power on, such as the end of flash_noface.sh, a Mac can leave the MIDI port offline until the
  // cable is replugged. One soft unplug and replug a moment after starting brings it online.
  if (usbStarted && esp_reset_reason() != ESP_RST_POWERON) {
    xTaskCreatePinnedToCore([](void *) {
      vTaskDelay(pdMS_TO_TICKS(1500));
      tud_disconnect();
      vTaskDelay(pdMS_TO_TICKS(500));
      tud_connect();
      vTaskDelete(nullptr);
    }, "usbreplug", 2048, nullptr, 1, nullptr, 0);
  }
  return usbStarted;
}

uint32_t noface_tud_write_n(uint8_t itf, const uint8_t packets[], uint32_t n) {
  if (!usbStarted || !tud_mounted()) return n; // nobody to hear it: taken, as a full USB queue would otherwise stall the router
  return tud_midi_n_packet_write_n(itf, packets, n);
}

uint32_t noface_tud_read_n(uint8_t packets[], uint32_t n) {
  if (!usbStarted || !tud_mounted()) return 0;
  return tud_midi_packet_read_n(packets, n);
}

// ---- Start --------------------------------------------------------------------------------------------------------------
void nofaceBegin() {
  loopTaskHandle = xTaskGetCurrentTaskHandle();
  nofaceKeybedStart();
  nofaceSoundStart();
  nofaceBtStart();
  nofaceOledStart();
}

namespace bt {
void setup();
void loop();
}

static void btTask(void *) {
  bt::setup();
  for (;;) bt::loop(); // its loop ends with delay(1)
}

// Above sound: its loop is short and sleeps 1 ms, so sound never starves it and a slow render never stalls Bluetooth.
void nofaceBtStart() { xTaskCreatePinnedToCore(btTask, "bt", 8192, nullptr, 5, nullptr, 0); }
