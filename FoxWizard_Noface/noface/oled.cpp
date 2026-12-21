// The 0.91" OLED: Shift's state, the octave, the Spare button's job and the last Shift + key. Its own low task on core 0, so an
// I2C transfer never holds up the keys or the sound. Also saves the Spare button's job, off the keybed task.

#include <Arduino.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <Wire.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "noface.h"
#include "noface_config.h"
#include "hotkeys.h"
#include "esp_sleep.h"

extern uint32_t lastMusicMs; // the main brain's last note in or out, so a playing loop or MIDI passing through keeps it awake

namespace {

U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, NOFACE_OLED_SCL_PIN, NOFACE_OLED_SDA_PIN);

constexpr uint32_t LAST_SHOWN_MS = 2000; // how long a button or key's name keeps the bottom line from a note, and covers the Guide
constexpr uint32_t PAIRED_SHOWN_MS = 5000; // how long the name of a device that just paired keeps the bottom line from a note


// The looper as tape machines show it, top left: a filled circle recording or overdubbing, a triangle playing, an open circle armed,
// a square stopped or paused, nothing with no loop.
void drawLoopSymbol() {
  const uint8_t st = nofacePanel.loopState;
  if (st == 2 || nofacePanel.loopOverdub) oled.drawDisc(4, 4, 4);
  else if (st == 3 && !nofacePanel.loopPaused) oled.drawTriangle(0, 0, 0, 8, 8, 4);
  else if (st == 1) oled.drawCircle(4, 4, 4);
  else if (st == 3 || st == 4) oled.drawBox(0, 0, 9, 9);
}

// The name of the last button or Shift + key. Empty when there is none.
void lastName(char *out, size_t n) {
  const uint8_t k = nofacePanel.lastKey;
  out[0] = 0;
  if (k == 0xFF) return;
  if (k == NOFACE_SHOW_FW) {
    // The Button Action as Patchling names it
    static const char *const ACTIONS[13] = {"Panic", "Pitch Up", "Pitch Down", "Mod", "CC Momentary", "CC Toggle", "Octave Up",
                                            "Octave Down", "Note Momentary", "Note Toggle", "Tap Tempo", "Looper", "Preset"};
    const uint8_t a = nofacePanel.fwAction;
    if (a == 12) snprintf(out, n, "FW: Preset %u", (unsigned)nofacePanel.preset); // the preset it went to
    else snprintf(out, n, "FW: %s", a < 13 ? ACTIONS[a] : "?");
    return;
  }
  if (k == NOFACE_SHOW_STICK) {
    const int v = nofacePanel.stickValue;
    switch (nofacePanel.stickWhat) {
      case STICK_SHOW_MOD: snprintf(out, n, "CC1 Mod %d", v); break;
      case STICK_SHOW_EXP: snprintf(out, n, "CC11 Exp %d", v); break;
      case STICK_SHOW_VOL: snprintf(out, n, "CC7 Vol %d", v); break;
      case STICK_SHOW_BEND: snprintf(out, n, "Bend %+d", v); break;
      case STICK_SHOW_VEL: if (v == 0) snprintf(out, n, "Vel: As Played"); else snprintf(out, n, "Vel Floor %d%%", v); break;
      case STICK_SHOW_KNOB_CC: snprintf(out, n, "Knob CC%d %d", NOFACE_KNOB_CC, v); break;
      case STICK_SHOW_CEILING: snprintf(out, n, "CC7 Ceiling %d", v); break;
      default: out[0] = 0;
    }
    return;
  }
  if (k == NOFACE_SHOW_SPARE) {
    const uint8_t j = nofacePanel.spare % SPARE_COUNT;
    if (j == SPARE_LOOPER) snprintf(out, n, "Looper Button");
    else if (j == SPARE_SUSTAIN) snprintf(out, n, "Sustain");
    else if (j == SPARE_PRESET) snprintf(out, n, "Preset %u", (unsigned)nofacePanel.preset); // the preset it went to
    else snprintf(out, n, nofacePanel.sustainOn ? "Sustain On" : "Sustain Off");
    return;
  }
  if (k >= 37 || !NOFACE_HOTKEYS[k].name) return;
  const NofaceHotkey &h = NOFACE_HOTKEYS[k];
  if (h.kind == HK_SPARE_NEXT) snprintf(out, n, "BtnB: %s", NOFACE_SPARE_NAMES[nofacePanel.spare % SPARE_COUNT]);
  else if (h.kind == HK_STICK_LEFT) snprintf(out, n, "Stick: %s", NOFACE_STICK_NAMES[nofacePanel.stickLeft % STICK_COUNT]);
  else if (h.kind == HK_OCT_DOWN || h.kind == HK_OCT_UP) snprintf(out, n, "Octave %+d", (int)nofacePanel.octave);
  else if (h.kind == HK_GUIDE) out[0] = 0; // the page itself shows
  else if (h.kind == HK_KNOB_MODE) snprintf(out, n, nofacePanel.knobMode == KNOB_CC ? "Knob: CC%d" : "Knob: Velocity", NOFACE_KNOB_CC);
  else if (h.kind == HK_USB_ROLE) out[0] = 0; // the hold shows while C5 is down, the page after
  else if (h.kind == HK_MAIN && h.type == NOFACE_ACT_BPM) snprintf(out, n, "BPM %u", (unsigned)nofacePanel.bpm);
  else if (h.kind == HK_MAIN && h.type == NOFACE_ACT_BARS) {
    if (nofacePanel.loopBars == 0) snprintf(out, n, "Bars: Free");
    else snprintf(out, n, "Bars: %u", (unsigned)nofacePanel.loopBars);
  }
  else if (h.kind == HK_KEY_CH_DOWN || h.kind == HK_KEY_CH_UP) snprintf(out, n, "Key Ch %d", nofacePanel.keyChannel + 1);
  else if (h.kind == HK_DRUM) snprintf(out, n, nofacePanel.drum ? "Drum: Ch10" : "Drum Off: Ch%d", nofacePanel.keyChannel + 1);
  else snprintf(out, n, "%s", h.name);
}

// Shift off: the looper and its bars, the tempo, the channel, the octave, the Spare job and the battery or USB, then the last
// button or a paired device until a note is played after it, or the last note.
// Shift on: Shift and the Guide page, with the last Shift + key over the Guide for 2 s.
// Draws text, and after the word Sustain a dot that is filled while the pedal is down, live.
void drawText(int x, int y, const char *text) {
  const char *at = strstr(text, "Sustain");
  if (!at) { oled.drawStr(x, y, text); return; }
  char head[32];
  const size_t n = (size_t)(at - text) + 7; // up to the end of the word
  snprintf(head, sizeof(head), "%.*s", (int)n, text);
  oled.drawStr(x, y, head);
  const int dotX = x + oled.getStrWidth(head) + 6 + 2; // a space, then the dot
  if (nofacePanel.pedalDown) oled.drawDisc(dotX, y - 4, 2);
  else oled.drawCircle(dotX, y - 4, 2);
  if (text[n]) oled.drawStr(dotX + 3, y, text + n); // the rest starts with its own space
}

void draw() {
  char line[32], name[32];
  lastName(name, sizeof(name));
  oled.clearBuffer();
  if (nofacePanel.usbSwitching) {
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr(0, 12, nofacePanel.usbSwitching == 2 ? "USB Host" : "USB Device");
    oled.drawStr(0, 26, "Restarting...");
  } else if (nofacePanel.shift == SHIFT_OFF) {
    drawLoopSymbol();
    oled.setFont(u8g2_font_6x10_tf);
    const uint8_t bars = nofacePanel.loopBars;
    // Fixed places, a space apart at the widest: 16Br ends at 37, the tempo is centered on 52, Ch16 on 80, Oct+2 starts at 98.
    if (bars == 0) snprintf(line, sizeof(line), "Free");
    else snprintf(line, sizeof(line), "%uBr", bars); // Br as on ARPnMIDI
    oled.drawStr(13, 8, line);
    snprintf(line, sizeof(line), "%u", (unsigned)nofacePanel.bpmNow);
    oled.drawStr(52 - oled.getStrWidth(line) / 2, 8, line);
    snprintf(line, sizeof(line), "Ch%d", nofaceKeyCh() + 1); // the keys' own channel
    oled.drawStr(80 - oled.getStrWidth(line) / 2, 8, line);
    snprintf(line, sizeof(line), "Oct%+d", (int)nofacePanel.octave);
    oled.drawStr(128 - oled.getStrWidth(line), 8, line);
    snprintf(line, sizeof(line), "BtnB: %s", NOFACE_SPARE_NAMES[nofacePanel.spare % SPARE_COUNT]);
    oled.drawStr(0, 18, line);
    int mv, pct;
    if (nofaceBattery(mv, pct)) snprintf(line, sizeof(line), "%d%%", pct);
    else snprintf(line, sizeof(line), "USB"); // no battery seen, so it runs on USB power
    oled.drawStr(128 - oled.getStrWidth(line), 18, line);
    // The bottom line: a button or key for 2 s, a device that just paired for 5 s, Pairing... while it runs. After that the
    // newer of the button and the paired device stays until a note is played after it, a stick comes back to rest or pairing starts.
    const uint32_t now = millis();
    auto after = [](uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; };
    uint8_t show = 0; // 1 the button or key, 2 Paired, 3 Pairing..., 4 the last note
    if (name[0] && now - nofacePanel.lastAtMs < LAST_SHOWN_MS) show = 1;
    else if (nofacePanel.pairedAtMs && now - nofacePanel.pairedAtMs < PAIRED_SHOWN_MS) show = 2;
    else if (nofacePanel.pairing) show = 3;
    else {
      const uint32_t cleared = nofacePanel.lineClearedAtMs;
      const bool note = nofacePanel.lastNote < 128;
      const uint32_t since = note && after(nofacePanel.noteAtMs, cleared) ? nofacePanel.noteAtMs : cleared;
      const bool nameOk = name[0] && after(nofacePanel.lastAtMs, since);
      const bool pairedOk = nofacePanel.pairedAtMs && after(nofacePanel.pairedAtMs, since);
      if (nameOk && !(pairedOk && after(nofacePanel.pairedAtMs, nofacePanel.lastAtMs))) show = 1;
      else if (pairedOk) show = 2;
      else if (note) show = 4;
    }
    int leftW = 0; // how far the bottom left text reaches, woz.lol shows to its right when there is room
    if (show == 1) { drawText(0, 28, name); leftW = oled.getStrWidth(name) + 10; }
    else if (show == 2) {
      snprintf(line, sizeof(line), "Paired: %s", nofacePanel.pairedName);
      oled.drawStr(0, 28, line);
      leftW = oled.getStrWidth(line);
    }
    else if (show == 3) { oled.drawStr(0, 28, "Pairing..."); leftW = oled.getStrWidth("Pairing..."); }
    else if (show == 4) { // the last note played, as C4 60 (60 is C4, so the lowest key is C2 36 at Oct 0)
      static const char *const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
      const int n = nofacePanel.lastNote;
      snprintf(line, sizeof(line), "%s%d %d", names[n % 12], n / 12 - 1, n);
      oled.drawStr(0, 28, line);
      leftW = oled.getStrWidth(line);
    }
    const int brandW = oled.getStrWidth("woz.lol");
    if (leftW + 6 <= 128 - brandW) oled.drawStr(128 - brandW, 28, "woz.lol");
    if (show == 1 && nofacePanel.lastKey == NOFACE_SHOW_STICK) {
      oled.drawHLine(0, 31, (nofacePanel.analogBar * 128 + 500) / 1000);
      for (int x : {0, 32, 64, 96, 127}) oled.drawPixel(x, 30); // min, 1/4, mid, 3/4, max
    }
  } else {
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr(0, 7, nofacePanel.shift == SHIFT_LOCKED ? "ShiftLocked" : "Shift");
    if (nofacePanel.pairing) snprintf(line, sizeof(line), "Pairing...");
    else snprintf(line, sizeof(line), "Guide %d/3", nofacePanel.guidePage + 1);
    oled.drawStr(128 - oled.getStrWidth(line), 7, line);
    if (nofacePanel.usbHolding) {
      oled.drawStr(0, 22, nofaceUsbIsDevice() ? "Hold For USB Host" : "Hold For USB Device");
    } else if (name[0] && millis() - nofacePanel.lastAtMs < LAST_SHOWN_MS) {
      oled.drawStr(0, 22, name);
    } else {
      oled.setFont(u8g2_font_5x7_tf);
      const uint8_t page = nofacePanel.guidePage % 3;
      for (int i = 0; i < 3; i++) oled.drawStr(0, 16 + 7 * i, NOFACE_GUIDE[page][i]);
      if (page == 0) oled.drawStr(128 - oled.getStrWidth("Build " NOFACE_BUILD), 30, "Build " NOFACE_BUILD); // room after BT
    }
  }
  oled.sendBuffer();
}

void saveSpare() {
  nofacePanel.spareDirty = false;
  Preferences prefs;
  prefs.begin("rfkey", false);
  prefs.putUChar("spare", nofacePanel.spare);
  prefs.putUChar("stick", nofacePanel.stickLeft);
  prefs.putUChar("keych", nofacePanel.keyChannel);
  prefs.putUChar("knob", nofacePanel.knobMode);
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
  Wire.begin(NOFACE_OLED_SDA_PIN, NOFACE_OLED_SCL_PIN, 400000);
  uint32_t shownChanges = 0xFFFFFFFF, shownAt = 0, lookedAt = 0;
  int shownPct = -2;
  bool nameUp = false;
  for (;;) {
    const uint32_t now = millis();
    // Looks for the screen every 2 s until it answers, so one plugged in late still starts.
    if (!nofacePanel.oledAddress && (lookedAt == 0 || now - lookedAt >= 2000)) {
      lookedAt = now | 1;
      const uint8_t a = findScreen();
      if (a) {
        oled.setI2CAddress(a * 2);
        oled.begin();
        nofacePanel.oledAddress = a;
        shownChanges = nofacePanel.changes - 1; // draws at once
      }
    }
    const uint32_t changes = nofacePanel.changes;
    // Redraw on a change, and once when a button or key's 2 s are up, so a note played in them shows.
    const bool nameDue = nameUp && now - nofacePanel.lastAtMs >= LAST_SHOWN_MS;
    static uint32_t pairedShown = 0; // redraw once when a paired name's 5 s are up
    if (nofacePanel.pairedAtMs && now - nofacePanel.pairedAtMs >= PAIRED_SHOWN_MS && pairedShown != nofacePanel.pairedAtMs) {
      pairedShown = nofacePanel.pairedAtMs;
      nofacePanel.changes = nofacePanel.changes + 1;
    }
    if (changes != shownChanges || nameDue) {
      shownChanges = changes;
      shownAt = now;
      nameUp = nofacePanel.lastKey != 0xFF && now - nofacePanel.lastAtMs < LAST_SHOWN_MS;
      if (nofacePanel.oledAddress) draw();
    }
    if (nofacePanel.spareDirty && now - shownAt > 1000) saveSpare(); // a burst of presses saves once
    int mv, pct = -1;
    if (!nofaceBattery(mv, pct)) pct = -1;
    if (pct != shownPct) { // the battery line follows the reading
      shownPct = pct;
      shownChanges = changes - 1;
    }
    // On battery (the percent shows), 15 minutes with no use: the screen says so, then the chip sleeps until switched off and on.
    // Fresh time and a signed gap: a press after this pass began must count as use, never as a long wait.
    const uint32_t lastUse = (int32_t)(lastMusicMs - nofaceLastUseMs) > 0 ? lastMusicMs : nofaceLastUseMs;
    if (pct >= 0 && (int32_t)(millis() - lastUse) >= (int32_t)NOFACE_SLEEP_MS) {
      if (nofacePanel.spareDirty) saveSpare();
      if (nofacePanel.oledAddress) {
        oled.clearBuffer();
        oled.setFont(u8g2_font_6x10_tf);
        oled.drawStr(0, 12, "Sleeping.");
        oled.drawStr(0, 26, "Press A Key To Wake.");
        oled.sendBuffer();
        vTaskDelay(pdMS_TO_TICKS(3000));
        oled.setPowerSave(1);
      }
      nofaceSleepNow = true; // the keybed task owns the matrix pins, it sleeps the chip
      for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

}  // namespace

void nofaceOledStart() { xTaskCreatePinnedToCore(oledTask, "oled", 4096, nullptr, 1, nullptr, 0); }
