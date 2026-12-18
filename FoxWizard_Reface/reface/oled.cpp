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

// Where the Shift + keys are, shown while Shift is on.
const char *const GROUP_LINES[2] = {"C2 Oct Ch Panic Spare", "C3 Stutter  C4 Looper"};

void draw() {
  const uint32_t now = millis();
  const RefacePanel p = {refacePanel.octave, refacePanel.spare, refacePanel.shift, refacePanel.lastKey, refacePanel.lastAtMs, 0, false};
  char top[24];
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x10_tf);
  const char *mode = p.shift == SHIFT_LOCKED ? "Shift Locked" : p.shift == SHIFT_HELD ? "Shift" : "FoxWizard";
  oled.drawStr(0, 7, mode); // 6x10 lines on baselines 7, 18 and 29, so the bottom line's descenders fit on the 32 rows
  snprintf(top, sizeof(top), "Oct %+d", (int)p.octave);
  oled.drawStr(128 - oled.getStrWidth(top), 7, top);
  const bool recent = p.lastKey < 37 && now - p.lastAtMs < LAST_SHOWN_MS && REFACE_HOTKEYS[p.lastKey].name;
  if (recent) {
    oled.setFont(u8g2_font_7x13B_tf);
    const RefaceHotkey &h = REFACE_HOTKEYS[p.lastKey];
    if (h.kind == HK_SPARE_NEXT) {
      char line[24];
      snprintf(line, sizeof(line), "Spare: %s", REFACE_SPARE_NAMES[p.spare % SPARE_COUNT]);
      oled.drawStr(0, 28, line);
    } else if (h.kind == HK_STICK_LEFT) {
      char line[24];
      snprintf(line, sizeof(line), "Stick Right: %s", REFACE_STICK_NAMES[refacePanel.stickLeft % STICK_COUNT]);
      oled.drawStr(0, 28, line);
    } else {
      oled.drawStr(0, 28, h.name);
    }
  } else if (p.shift != SHIFT_OFF) {
    oled.drawStr(0, 18, GROUP_LINES[0]);
    oled.drawStr(0, 29, GROUP_LINES[1]);
  } else {
    char line[24];
    snprintf(line, sizeof(line), "Spare: %s", REFACE_SPARE_NAMES[p.spare % SPARE_COUNT]);
    oled.drawStr(0, 18, line);
    int mv, pct;
    if (refaceBattery(mv, pct)) snprintf(line, sizeof(line), "Battery %d%%", pct);
    else snprintf(line, sizeof(line), "Battery --");
    oled.drawStr(0, 29, line);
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
      nameUp = refacePanel.lastKey < 37 && now - refacePanel.lastAtMs < LAST_SHOWN_MS;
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
