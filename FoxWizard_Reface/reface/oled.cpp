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
constexpr uint32_t GUIDE_STEP_MS = 2000; // how long each Guide page shows while Shift is on


// The looper as tape machines show it, top left: a filled circle recording or overdubbing, a triangle playing, an open circle armed,
// a square stopped or paused, nothing with no loop.
void drawLoopSymbol() {
  const uint8_t st = refacePanel.loopState;
  if (st == 2 || refacePanel.loopOverdub) oled.drawDisc(4, 4, 4);
  else if (st == 3 && !refacePanel.loopPaused) oled.drawTriangle(0, 0, 0, 8, 8, 4);
  else if (st == 1) oled.drawCircle(4, 4, 4);
  else if (st == 3 || st == 4) oled.drawBox(0, 0, 9, 9);
}

// The name of the last button or Shift + key, for 2 s after it is pressed. Empty when there is none.
void lastName(char *out, size_t n) {
  const uint8_t k = refacePanel.lastKey;
  out[0] = 0;
  if (k == 0xFF || millis() - refacePanel.lastAtMs >= LAST_SHOWN_MS) return;
  if (k == REFACE_SHOW_FW) {
    // The Button Action as Patchling names it
    static const char *const ACTIONS[13] = {"Panic", "Pitch Up", "Pitch Down", "Mod", "CC Momentary", "CC Toggle", "Octave Up",
                                            "Octave Down", "Note Momentary", "Note Toggle", "Tap Tempo", "Looper", "Preset"};
    const uint8_t a = refacePanel.fwAction;
    snprintf(out, n, "FW: %s", a < 13 ? ACTIONS[a] : "?");
    return;
  }
  if (k == REFACE_SHOW_STICK) {
    const int v = refacePanel.stickValue;
    switch (refacePanel.stickWhat) {
      case STICK_SHOW_MOD: snprintf(out, n, "CC1 Mod %d", v); break;
      case STICK_SHOW_EXP: snprintf(out, n, "CC11 Exp %d", v); break;
      case STICK_SHOW_VOL: snprintf(out, n, "CC7 Vol %d", v); break;
      case STICK_SHOW_BEND: snprintf(out, n, "Bend %+d", v); break;
      case STICK_SHOW_VEL: if (v == 0) snprintf(out, n, "Vel: As Played"); else snprintf(out, n, "Vel Floor %d%%", v); break;
      case STICK_SHOW_KNOB_CC: snprintf(out, n, "Knob CC%d %d", REFACE_KNOB_CC, v); break;
      case STICK_SHOW_CEILING: snprintf(out, n, "CC7 Ceiling %d", v); break;
      default: out[0] = 0;
    }
    return;
  }
  if (k == REFACE_SHOW_SPARE) {
    const uint8_t j = refacePanel.spare % SPARE_COUNT;
    if (j == SPARE_LOOPER) snprintf(out, n, "Looper Button");
    else if (j == SPARE_SUSTAIN) snprintf(out, n, "Sustain");
    else snprintf(out, n, refacePanel.sustainOn ? "Sustain On" : "Sustain Off");
    return;
  }
  if (k >= 37 || !REFACE_HOTKEYS[k].name) return;
  const RefaceHotkey &h = REFACE_HOTKEYS[k];
  if (h.kind == HK_SPARE_NEXT) snprintf(out, n, "Spare: %s", REFACE_SPARE_NAMES[refacePanel.spare % SPARE_COUNT]);
  else if (h.kind == HK_STICK_LEFT) snprintf(out, n, "Stick: %s", REFACE_STICK_NAMES[refacePanel.stickLeft % STICK_COUNT]);
  else if (h.kind == HK_OCT_DOWN || h.kind == HK_OCT_UP) snprintf(out, n, "Octave %+d", (int)refacePanel.octave);
  else if (h.kind == HK_GUIDE) out[0] = 0; // the page itself shows
  else if (h.kind == HK_KNOB_MODE) snprintf(out, n, refacePanel.knobMode == KNOB_CC ? "Knob: CC%d" : "Knob: Velocity", REFACE_KNOB_CC);
  else if (h.kind == HK_USB_ROLE) out[0] = 0; // the hold shows while C5 is down, the page after
  else if (h.kind == HK_MAIN && h.type == REFACE_ACT_BPM) snprintf(out, n, "BPM %u", (unsigned)refacePanel.bpm);
  else if (h.kind == HK_MAIN && h.type == REFACE_ACT_BARS) {
    if (refacePanel.loopBars == 0) snprintf(out, n, "Bars: Free");
    else snprintf(out, n, "Bars: %u", (unsigned)refacePanel.loopBars);
  }
  else if (h.kind == HK_KEY_CH_DOWN || h.kind == HK_KEY_CH_UP) snprintf(out, n, "Key Ch %d", refacePanel.keyChannel + 1);
  else snprintf(out, n, "%s", h.name);
}

// Shift off: the looper and its bars, the octave, the Spare job and the battery, then the last button for 2 s.
// Shift on: Shift and the Guide page, with the last Shift + key over the Guide for 2 s.
void draw() {
  char line[32], name[32];
  lastName(name, sizeof(name));
  oled.clearBuffer();
  if (refacePanel.usbSwitching) {
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr(0, 12, refacePanel.usbSwitching == 2 ? "USB Host" : "USB Device");
    oled.drawStr(0, 26, "Restarting...");
  } else if (refacePanel.shift == SHIFT_OFF) {
    drawLoopSymbol();
    oled.setFont(u8g2_font_6x10_tf);
    const uint8_t bars = refacePanel.loopBars;
    if (bars == 0) snprintf(line, sizeof(line), "Free");
    else snprintf(line, sizeof(line), bars == 1 ? "%u Bar" : "%u Bars", bars);
    oled.drawStr(13, 8, line);
    snprintf(line, sizeof(line), "Oct %+d", (int)refacePanel.octave);
    oled.drawStr(128 - oled.getStrWidth(line), 8, line);
    snprintf(line, sizeof(line), "Ch%d", refacePanel.keyChannel + 1); // the keys' own channel, between Bars ("16 Bars" ends at 55) and Oct (from 92)
    oled.drawStr(74 - oled.getStrWidth(line) / 2, 8, line);
    snprintf(line, sizeof(line), "Spare: %s", REFACE_SPARE_NAMES[refacePanel.spare % SPARE_COUNT]);
    oled.drawStr(0, 18, line);
    int mv, pct;
    if (refaceBattery(mv, pct)) snprintf(line, sizeof(line), "%d%%", pct);
    else snprintf(line, sizeof(line), "Bat --");
    oled.drawStr(128 - oled.getStrWidth(line), 18, line);
    if (name[0]) oled.drawStr(0, 28, name);
    if (name[0] && refacePanel.lastKey == REFACE_SHOW_STICK) oled.drawHLine(0, 31, (refacePanel.analogBar * 128 + 500) / 1000);
  } else {
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr(0, 7, refacePanel.shift == SHIFT_LOCKED ? "ShiftLocked" : "Shift");
    snprintf(line, sizeof(line), "Guide %d/3", refacePanel.guidePage + 1);
    oled.drawStr(128 - oled.getStrWidth(line), 7, line);
    if (refacePanel.usbHolding) {
      oled.drawStr(0, 22, refaceUsbIsDevice() ? "Hold For USB Host" : "Hold For USB Device");
    } else if (name[0]) {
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
  prefs.putUChar("keych", refacePanel.keyChannel);
  prefs.putUChar("knob", refacePanel.knobMode);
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
    // While Shift is on the Guide steps to the next octave every 2 s, from C2 each time Shift goes on.
    static uint32_t pageAt = 0;
    static uint8_t lastShift = SHIFT_OFF, lastPage = 0;
    if (refacePanel.shift != lastShift) { lastShift = refacePanel.shift; pageAt = now; }
    if (refacePanel.guidePage != lastPage) { lastPage = refacePanel.guidePage; pageAt = now; } // C5 turned it: a full 2 s
    if (refacePanel.usbHolding) pageAt = now;
    if (refacePanel.shift != SHIFT_OFF && now - pageAt >= GUIDE_STEP_MS) {
      pageAt = now;
      refacePanel.guidePage = (refacePanel.guidePage + 1) % 3;
      lastPage = refacePanel.guidePage;
      refacePanel.changes = refacePanel.changes + 1;
    }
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
