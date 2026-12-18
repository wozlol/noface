// The 0.91" OLED: Shift's state, the octave, the Spare button's job and the last Shift + key. Its own low task on core 0, so an
// I2C transfer never holds up the keys or the sound. Also saves the Spare button's job, off the keybed task.

#include <Arduino.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <Wire.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "reface.h"
#include "reface_config.h"
#include "hotkeys.h"

namespace {

U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, REFACE_OLED_SCL_PIN, REFACE_OLED_SDA_PIN);

constexpr uint32_t LAST_SHOWN_MS = 2000; // how long a Shift + key's name stays up


// The three lights as on the main board: IN yellow, USB green, OUT red. A filled dot is lit.
void drawLights() {
  static const char *const LABELS[3] = {"IN", "USB", "OUT"};
  const uint8_t levels[3] = {refacePanel.ledIn, refacePanel.ledUsb, refacePanel.ledOut};
  oled.setFont(u8g2_font_4x6_tf);
  int x = 0;
  for (int i = 0; i < 3; i++) {
    if (levels[i] >= 16) oled.drawDisc(x + 3, 3, 3);
    else oled.drawCircle(x + 3, 3, 3);
    oled.drawStr(x + 8, 6, LABELS[i]);
    x += 8 + oled.getStrWidth(LABELS[i]) + 4;
  }
}

const char *loopText() {
  if (refacePanel.loopOverdub) return "Loop: Overdub";
  switch (refacePanel.loopState) {
    case 1: return "Loop: Armed";
    case 2: return "Loop: Recording";
    case 3: return refacePanel.loopPaused ? "Loop: Paused" : "Loop: Playing";
    case 4: return "Loop: Stopped";
    default: return "Loop: Empty";
  }
}

// The name of the last button or Shift + key, for 2 s after it is pressed. Empty when there is none.
void lastName(char *out, size_t n) {
  const uint8_t k = refacePanel.lastKey;
  out[0] = 0;
  if (k == 0xFF || millis() - refacePanel.lastAtMs >= LAST_SHOWN_MS) return;
  if (k == REFACE_SHOW_FW) { snprintf(out, n, "FW Button"); return; }
  if (k == REFACE_SHOW_SPARE) {
    static const char *const JOBS[SPARE_COUNT] = {"Looper Button", "Panic", "Sustain"};
    snprintf(out, n, "%s", JOBS[refacePanel.spare % SPARE_COUNT]);
    return;
  }
  if (k >= 37 || !REFACE_HOTKEYS[k].name) return;
  const RefaceHotkey &h = REFACE_HOTKEYS[k];
  if (h.kind == HK_SPARE_NEXT) snprintf(out, n, "Spare: %s", REFACE_SPARE_NAMES[refacePanel.spare % SPARE_COUNT]);
  else if (h.kind == HK_STICK_LEFT) snprintf(out, n, "Stick: %s", REFACE_STICK_NAMES[refacePanel.stickLeft % STICK_COUNT]);
  else if (h.kind == HK_OCT_DOWN || h.kind == HK_OCT_UP) snprintf(out, n, "Octave %+d", (int)refacePanel.octave);
  else if (h.kind == HK_GUIDE) out[0] = 0; // the page itself shows
  else snprintf(out, n, "%s", h.name);
}

// Shift off: the lights and octave, the looper, then the last button or the Spare job and the battery.
// Shift on: Shift and the Guide page, with the last Shift + key over the Guide for 2 s.
void draw() {
  char line[32], name[32];
  lastName(name, sizeof(name));
  oled.clearBuffer();
  if (refacePanel.shift == SHIFT_OFF) {
    drawLights();
    oled.setFont(u8g2_font_6x10_tf);
    snprintf(line, sizeof(line), "Oct %+d", (int)refacePanel.octave);
    oled.drawStr(128 - oled.getStrWidth(line), 7, line);
    oled.drawStr(0, 18, loopText());
    if (name[0]) {
      oled.drawStr(0, 29, name);
    } else {
      snprintf(line, sizeof(line), "Spare: %s", REFACE_SPARE_NAMES[refacePanel.spare % SPARE_COUNT]);
      oled.drawStr(0, 29, line);
      int mv, pct;
      if (refaceBattery(mv, pct)) snprintf(line, sizeof(line), "%d%%", pct);
      else snprintf(line, sizeof(line), "Bat --");
      oled.drawStr(128 - oled.getStrWidth(line), 29, line);
    }
  } else {
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr(0, 7, refacePanel.shift == SHIFT_LOCKED ? "Shift Locked" : "Shift");
    snprintf(line, sizeof(line), "Guide %d/3", refacePanel.guidePage + 1);
    oled.drawStr(128 - oled.getStrWidth(line), 7, line);
    if (name[0]) {
      oled.drawStr(0, 22, name);
    } else {
      oled.setFont(u8g2_font_5x7_tf);
      const uint8_t page = refacePanel.guidePage % 3;
      for (int i = 0; i < 3; i++) oled.drawStr(0, 16 + 7 * i, REFACE_GUIDE[page][i]);
    }
  }
  oled.sendBuffer();
}

void saveSpare() {
  refacePanel.spareDirty = false;
  Preferences prefs;
  prefs.begin("rfkey", false);
  prefs.putUChar("spare", refacePanel.spare);
  prefs.putUChar("stick", refacePanel.stickLeft);
  prefs.end();
}

// The screen's I2C address, 0x3C or 0x3D, 0 when neither answers.
uint8_t findScreen() {
  for (uint8_t a : {0x3C, 0x3D}) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) return a;
  }
  return 0;
}

void oledTask(void *) {
  Wire.begin(REFACE_OLED_SDA_PIN, REFACE_OLED_SCL_PIN, 400000);
  uint32_t shownChanges = 0xFFFFFFFF, shownAt = 0, lookedAt = 0;
  int shownPct = -2;
  bool nameUp = false;
  for (;;) {
    const uint32_t now = millis();
    // Looks for the screen every 2 s until it answers, so one plugged in late still starts.
    if (!refacePanel.oledAddress && (lookedAt == 0 || now - lookedAt >= 2000)) {
      lookedAt = now | 1;
      const uint8_t a = findScreen();
      if (a) {
        oled.setI2CAddress(a * 2);
        oled.begin();
        refacePanel.oledAddress = a;
        shownChanges = refacePanel.changes - 1; // draws at once
      }
    }
    const uint32_t changes = refacePanel.changes;
    // Redraw on a change, and once when a Shift + key's name times out.
    const bool nameDue = nameUp && now - refacePanel.lastAtMs >= LAST_SHOWN_MS;
    if (changes != shownChanges || nameDue) {
      shownChanges = changes;
      shownAt = now;
      nameUp = refacePanel.lastKey != 0xFF && now - refacePanel.lastAtMs < LAST_SHOWN_MS;
      if (refacePanel.oledAddress) draw();
    }
    if (refacePanel.spareDirty && now - shownAt > 1000) saveSpare(); // a burst of presses saves once
    int mv, pct = -1;
    if (!refaceBattery(mv, pct)) pct = -1;
    if (pct != shownPct) { // the battery line follows the reading
      shownPct = pct;
      shownChanges = changes - 1;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

}  // namespace

void refaceOledStart() { xTaskCreatePinnedToCore(oledTask, "oled", 4096, nullptr, 1, nullptr, 0); }
