// The keybed: the matrix scan and velocity of the matrix bring-up sketch (confirmed on hardware), as a task. Its notes
// are MIDI bytes on channel 1 that the main brain reads as its TRS/DIN input, so Patchling routes the keys as "TRS/DIN In".

#include <Arduino.h>
#include "esp_sleep.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <Preferences.h>

#include "noface.h"
#include "noface_config.h"
#include "noface_pipe.h"
#include "hotkeys.h"

volatile uint32_t nofaceLastUseMs = 0;
volatile bool nofaceSleepNow = false;
NofacePanel nofacePanel = {0, SPARE_LOOPER, SHIFT_OFF, 0xFF, 0, 0, false, STICK_CC11, 0, 0, 0, 0, -1, 0,
                            0, 0, 0, 0, false, false, 0, 0, 120, 120, 0, -2, false, NOFACE_KEY_CHANNEL, 0, 0, 0, false, 0, 127, 0, 0, 0xFF, false, 0, {0}, false, false}; // in field order

namespace {

NofaceRing<1024> keyBytes; // keybed task writes, the main loop reads
NofaceRing<128> hotBytes;  // Shift + key actions, 3 bytes each: type, a, down

enum KeyState : uint8_t { KEY_IDLE, KEY_ARMED, KEY_ON };
KeyState keyState[7][6];
uint32_t armedAt[7][6];
bool restingMap[7][12];
volatile bool cellDown[12]; // BK0 panel cells, by MK index
volatile bool cellResting[12];
uint8_t sentNote[7][6];    // the note a held key sent, so its Note Off matches after an octave change
uint8_t sentChannel[7][6]; // and its channel, so it matches after a Live Ch change
bool keyHot[7][6];         // a held key that went down with Shift on: its release is the hotkey's, not a Note Off
volatile bool btHeld = false;
uint32_t usbHoldAt = 0; // when Shift + B3 went down, 0 while up

// Shift: held, or locked by two taps until the next press.
bool shiftHeld = false, shiftLocked = false, shiftSwallow = false, shiftUsed = false;
uint32_t shiftPressAt = 0, shiftTapAt = 0;
uint8_t spareDownJob = SPARE_LOOPER; // the Spare button's release goes with the job it was pressed in

bool shiftOn() { return shiftHeld || shiftLocked; }

void panelChanged() { nofacePanel.changes = nofacePanel.changes + 1; }

void showShift() {
  nofacePanel.shift = shiftLocked ? SHIFT_LOCKED : shiftHeld ? SHIFT_HELD : SHIFT_OFF;
  if (nofacePanel.shift == SHIFT_OFF) nofacePanel.guidePage = 0; // the Guide starts at C2 next time
  panelChanged();
}

void strobeIdle() {
  for (int bk = 0; bk < 7; bk++) digitalWrite(NOFACE_BK_PINS[bk], HIGH);
}

// Deep sleep that a key or button wakes. Every strobe is held LOW, so a press pulls its sense line LOW. Only sense lines the chip
// can watch while asleep (GPIO 0-21) and that rest HIGH right now are watched. Waking restarts the keyboard.
void sleepUntilPress() {
  for (int bk = 0; bk < 7; bk++) digitalWrite(NOFACE_BK_PINS[bk], LOW);
  delay(5);
  uint64_t mask = 0;
  for (int mk = 0; mk < 12; mk++) {
    const int pin = NOFACE_MK_PINS[mk];
    if (pin > 21 || digitalRead(pin) == LOW) continue;
    mask |= 1ULL << pin;
  }
  for (int bk = 0; bk < 7; bk++) gpio_hold_en((gpio_num_t)NOFACE_BK_PINS[bk]);
  gpio_deep_sleep_hold_en();
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON); // keeps the pull-ups on
  if (mask) esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  for (int pin = 0; pin <= 21; pin++) {
    if (!(mask & (1ULL << pin))) continue;
    rtc_gpio_pulldown_dis((gpio_num_t)pin);
    rtc_gpio_pullup_en((gpio_num_t)pin);
  }
  esp_deep_sleep_start();
}

void selectStrobe(int bk) {
  strobeIdle();
  digitalWrite(NOFACE_BK_PINS[bk], LOW);
  delayMicroseconds(NOFACE_STROBE_SETTLE_US);
}

bool readContact(int mk) { return digitalRead(NOFACE_MK_PINS[mk]) == LOW; }

int noteNumber(int bk, int position) {
  const int slot = bk * 6 + position;
  if (slot < NOFACE_KEY_SLOT_OFFSET) return -1;
  return NOFACE_LOWEST_NOTE + slot - NOFACE_KEY_SLOT_OFFSET;
}

// A whole message goes in or none of it, so the main brain never reads half a note.
void sendBytes(const uint8_t *b, uint8_t n) {
  if (keyBytes.space() < n) return;
  for (uint8_t i = 0; i < n; ++i) keyBytes.push(b[i]);
}

#if NOFACE_VELOCITY_POT
uint16_t velPotRaw = 0;
#endif

int velocityFor(uint32_t dt) {
  if (dt < 1) dt = 1;
  int v = (int)lroundf(NOFACE_VEL_CALIBRATION - 100.0f * log10f((float)dt));
  if (v > 127) v = 127;
  if (v < 1) v = 1;
#if NOFACE_VELOCITY_POT
  v = v + (int)((127 - v) * (uint32_t)velPotRaw / 4095);
#endif
  return v;
}

void mainAction(uint8_t type, uint8_t a, bool down) {
  if (hotBytes.space() < 3) return;
  hotBytes.push(type);
  hotBytes.push(a);
  hotBytes.push(down ? 1 : 0);
}

void sendSustain(bool down) {
  const uint8_t m[3] = {(uint8_t)(0xB0 | nofaceKeyCh()), 64, (uint8_t)(down ? 127 : 0)};
  sendBytes(m, 3);
  if (down != nofacePanel.pedalDown) { nofacePanel.pedalDown = down; panelChanged(); } // after the pedal is out, the screen is second
}

void hotkey(int k, bool down) {
  if (k < 0 || k >= 37) return;
  const NofaceHotkey &h = NOFACE_HOTKEYS[k];
  switch (h.kind) {
    case HK_MAIN: mainAction(h.type, h.a, down); break;
    case HK_OCT_DOWN: if (down && nofacePanel.octave > -2) nofacePanel.octave = nofacePanel.octave - 1; break;
    case HK_OCT_UP: if (down && nofacePanel.octave < 2) nofacePanel.octave = nofacePanel.octave + 1; break;
    case HK_SPARE_NEXT:
      if (down) {
        if (nofacePanel.sustainOn) { nofacePanel.sustainOn = false; sendSustain(false); } // the pedal never stays down
        nofacePanel.spare = (nofacePanel.spare + 1) % SPARE_COUNT;
        nofacePanel.spareDirty = true;
      }
      break;
    case HK_BLUETOOTH: btHeld = down; break;
    case HK_KNOB_MODE:
      if (down) {
        nofacePanel.knobMode = nofacePanel.knobMode == KNOB_CC ? KNOB_VELOCITY : KNOB_CC;
        nofacePanel.spareDirty = true; // saved with the Spare job
      }
      break;
    case HK_KEY_CH_DOWN:
    case HK_KEY_CH_UP:
      if (down) {
        nofacePanel.drum = false; // Key Ch ends Drum and steps the saved channel
        nofacePanel.keyChannel = (uint8_t)((nofacePanel.keyChannel + (h.kind == HK_KEY_CH_UP ? 1 : 15)) & 0x0F);
        nofacePanel.spareDirty = true; // saved with the Spare job
      }
      break;
    case HK_USB_ROLE: // a quick press: the next Guide page. Held 2 s: the USB port, see serviceUsbHold
      if (down) {
        usbHoldAt = millis() | 1;
        nofacePanel.usbHolding = true;
      } else {
        if (usbHoldAt) nofacePanel.guidePage = (nofacePanel.guidePage + 1) % 3; // let go before the switch
        usbHoldAt = 0;
        nofacePanel.usbHolding = false;
      }
      panelChanged();
      break;
    case HK_CC: { // 127 while held, 0 on release, on the key channel
      const uint8_t m[3] = {(uint8_t)(0xB0 | nofaceKeyCh()), h.a, (uint8_t)(down ? 127 : 0)};
      sendBytes(m, 3);
      break;
    }
    case HK_DRUM: if (down) nofacePanel.drum = !nofacePanel.drum; break;
    case HK_STICK_LEFT:
      if (down) {
        nofacePanel.stickLeft = (nofacePanel.stickLeft + 1) % STICK_COUNT;
        nofacePanel.spareDirty = true;
      }
      break;
    default: break;
  }
  if (down && h.kind != HK_NONE) {
    nofacePanel.lastKey = (uint8_t)k;
    nofacePanel.lastAtMs = millis();
  }
  panelChanged();
}

void noteOn(int bk, int position, int velocity) {
  nofaceLastUseMs = millis();
  const int key = noteNumber(bk, position);
  if (key < 0) return;
  if (shiftOn()) {
    keyHot[bk][position] = true;
    shiftUsed = true;
    hotkey(key - NOFACE_LOWEST_NOTE, true);
    return;
  }
  keyHot[bk][position] = false;
  const int note = constrain(key + 12 * nofacePanel.octave, 0, 127);
  sentNote[bk][position] = (uint8_t)note;
  const uint8_t ch = nofaceKeyCh();
  sentChannel[bk][position] = ch;
  const uint8_t m[3] = {(uint8_t)(0x90 | ch), (uint8_t)note, (uint8_t)velocity};
  sendBytes(m, 3);
  nofacePanel.lastNote = (uint8_t)note; // after the note is out, the screen is second
  nofacePanel.noteAtMs = millis();
  panelChanged();
}

void noteOff(int bk, int position) {
  const int key = noteNumber(bk, position);
  if (key < 0) return;
  if (keyHot[bk][position]) {
    keyHot[bk][position] = false;
    hotkey(key - NOFACE_LOWEST_NOTE, false);
    return;
  }
  const uint8_t m[3] = {(uint8_t)(0x80 | sentChannel[bk][position]), sentNote[bk][position], 0};
  sendBytes(m, 3);
}

void onShift(bool down) {
  const uint32_t now = millis();
  if (down) {
    shiftHeld = true;
    shiftPressAt = now;
    shiftUsed = false;
    if (shiftLocked) {
      shiftLocked = false; // this press ends the lock, and works as a held Shift until released
      shiftSwallow = true;
    } else if (shiftTapAt && now - shiftTapAt < NOFACE_SHIFT_DOUBLE_MS) {
      shiftLocked = true;
      shiftSwallow = true;
    }
    shiftTapAt = 0;
  } else {
    shiftHeld = false;
    if (!shiftSwallow && !shiftUsed && now - shiftPressAt < NOFACE_SHIFT_TAP_MS) shiftTapAt = now | 1;
    shiftSwallow = false;
  }
  showShift();
}

void onSpare(bool down) {
  if (down) spareDownJob = nofacePanel.spare;
  switch (spareDownJob) {
    case SPARE_LOOPER: mainAction(NOFACE_ACT_LOOPER, NOFACE_LOOP_BUTTON, down); break;
    case SPARE_SUSTAIN: sendSustain(down); break;
    case SPARE_SUSTAIN_TOGGLE:
      if (down) {
        nofacePanel.sustainOn = !nofacePanel.sustainOn;
        sendSustain(nofacePanel.sustainOn);
      }
      break;
    case SPARE_PRESET: mainAction(NOFACE_ACT_PRESET, 0, down); break;
  }
}

void showButton(uint8_t which) {
  nofacePanel.lastKey = which;
  nofacePanel.lastAtMs = millis();
  panelChanged();
}

void onCellEdge(int mk, bool down) {
  nofaceLastUseMs = millis();
  if (mk == NOFACE_CELL_SHIFT) onShift(down);
  if (mk == NOFACE_CELL_SPARE) onSpare(down);
  if (down && mk == NOFACE_CELL_SPARE) showButton(NOFACE_SHOW_SPARE);
  if (down && mk == NOFACE_CELL_FW) showButton(NOFACE_SHOW_FW);
}

bool isCell(int mk) {
  return mk >= 0 && (mk == NOFACE_CELL_FW || mk == NOFACE_CELL_SHIFT || mk == NOFACE_CELL_SPARE);
}

#if NOFACE_JOYSTICK
// Center is read at start. A change is sent only when it moves past a small step, so a resting stick sends nothing.
int joyCenterX = 2048, joyCenterY = 2048;
int lastModCc = -1, lastExprCc = -1, lastVolCc = -1, lastBend = -1;
bool stickResend = false; // the stick's values go out again on a new key channel, not a move, so the screen keeps "Key Ch"

// Shift + B3 held 2 s: the USB port switches between Device (a computer, flashing) and Host (a USB keyboard or synth plugged in),
// saved where Patchling's USB Port setting keeps it, and the keyboard restarts as the other kind. Factory Reset makes it Device.
void serviceUsbHold() {
  if (!usbHoldAt || millis() - usbHoldAt < NOFACE_USB_HOLD_MS) return;
  usbHoldAt = 0;
  nofacePanel.usbHolding = false;
  const bool toHost = nofaceUsbIsDevice();
  nofacePanel.usbSwitching = toHost ? 2 : 1;
  panelChanged();
  Preferences p;
  p.begin("fwbt", false);
  p.putUChar("usbrole", toHost ? 0 : 1);
  p.end();
  vTaskDelay(pdMS_TO_TICKS(1200)); // the screen says where it is going first
  ESP.restart();
}

// Key Ch moved the keys to a new channel: the pedal and the bend let go on the old one, the stick and a toggled pedal
// carry over to the new one. Held keys still end on the channel they started on.
uint8_t servedChannel = 0xFF; // set from the saved channel on the first pass
void serviceKeyChannel() {
  const uint8_t ch = nofaceKeyCh();
  if (ch == servedChannel) return;
  if (servedChannel == 0xFF) { servedChannel = ch; return; } // power on: nothing was sent yet
  const uint8_t pedalUp[3] = {(uint8_t)(0xB0 | servedChannel), 64, 0};
  const uint8_t bendCenter[3] = {(uint8_t)(0xE0 | servedChannel), 0x00, 0x40};
  sendBytes(pedalUp, 3);
  sendBytes(bendCenter, 3);
  servedChannel = ch;
  lastModCc = lastExprCc = lastVolCc = lastBend = -1;
  stickResend = true;
  if (nofacePanel.sustainOn) sendSustain(true);
}

// What a stick or knob sends, on the screen until a note is played after it, with a bar along the bottom row for how far across it
// is. A stick back at rest clears it at once. Not at power on, when every value goes out once, nor on a Key Ch resend.
bool stickPrimed = false;
void showAnalog(uint8_t what, int value, uint16_t permille) {
  if (!stickPrimed || stickResend) return;
  nofacePanel.stickWhat = what;
  nofacePanel.stickValue = (int16_t)value;
  nofacePanel.analogBar = permille > 1000 ? 1000 : permille;
  nofacePanel.lastKey = NOFACE_SHOW_STICK;
  nofacePanel.lastAtMs = millis();
  panelChanged();
}
void showRest(uint8_t what) {
  if (!stickPrimed || stickResend) return;
  if (nofacePanel.lastKey != NOFACE_SHOW_STICK || nofacePanel.stickWhat != what) return;
  nofacePanel.lastKey = 0xFF;
  nofacePanel.lineClearedAtMs = millis();
  panelChanged();
}

// Four ADC reads averaged, then smoothed: the ESP32's ADC wanders tens of counts at rest.
int readAvg(int pin) {
  int sum = 0;
  for (int i = 0; i < 4; i++) sum += analogRead(pin);
  return sum >> 2;
}
// A move bigger than the ADC's wander lands at once, so a control at its end reads its end the same moment. Only inside that
// wander does a read move 1/2^shift of the way, which keeps a resting stick or knob still.
constexpr int SMOOTH_BAND = 32; // counts of 4095, the ESP32 ADC's wander at rest
struct Smooth {
  uint8_t shift;
  int32_t acc = -1;
  int step(int raw) {
    if (acc < 0 || abs(raw - (acc >> shift)) > SMOOTH_BAND) acc = raw << shift;
    else acc += raw - (acc >> shift);
    return acc >> shift;
  }
};
Smooth smoothX{2}, smoothY{2}, smoothVel{3}, smoothCeiling{3};

// A 0-127 value that moves only when the reading is 1.5 steps away from where it was sent, so a resting knob or stick never
// flickers between two numbers. The ends always land.
int hold127(int raw4095, int last) {
  constexpr int END = 40; // within this of either end counts as the end, so 0 and 127 land even if the ADC falls short
  const int target = raw4095 >= 4095 - END ? 127 : raw4095 <= END ? 0 : (raw4095 - END) * 127 / (4095 - 2 * END);
  if (last < 0) return target;
  const int lastCenter = last * 4095 / 127;
  if (abs(raw4095 - lastCenter) < 48 && target != 0 && target != 127) return last;
  return target;
}

void serviceJoystick() {
  const int rawX = smoothX.step(readAvg(NOFACE_JOY_X_PIN));
  const int y = smoothY.step(readAvg(NOFACE_JOY_Y_PIN));
  nofacePanel.joyX = (uint16_t)rawX;
  nofacePanel.joyY = (uint16_t)y;
  const int dead = NOFACE_JOY_DEAD;
  // How far past the dead zone each way, 0-4095, from the raw ends. Mirroring swaps the two sides, so both still reach full.
  const int high = rawX > joyCenterX + dead ? (rawX - joyCenterX - dead) * 4095 / max(1, 4095 - joyCenterX - dead) : 0;
  const int low = rawX < joyCenterX - dead ? (joyCenterX - dead - rawX) * 4095 / max(1, joyCenterX - dead) : 0;
  // The stick's real reach counts as full (NOFACE_JOY_REACH), so mod, Exp and Vol reach their ends.
  const int modRaw = constrain((NOFACE_JOY_X_INVERT ? low : high) * 1000 / NOFACE_JOY_REACH, 0, 4095);
  const int otherFull = constrain((NOFACE_JOY_X_INVERT ? high : low) * 1000 / NOFACE_JOY_REACH, 0, 4095);
  const int otherRaw = otherFull > NOFACE_JOY_OTHER_TRIM ? (otherFull - NOFACE_JOY_OTHER_TRIM) * 4095 / (4095 - NOFACE_JOY_OTHER_TRIM) : 0;
  const int mod = hold127(modRaw, lastModCc);
  static int lastOther = -1;
  lastOther = hold127(otherRaw, lastOther);
  const int expr = 127 - lastOther;
  int dy = y - joyCenterY;
  if (abs(dy) < dead) dy = 0;
  else dy += dy > 0 ? -dead : dead;
  if (!NOFACE_JOY_Y_INVERT) dy = -dy; // down raises the pitch
  const int span = max(1, ((dy > 0 ? 4095 - joyCenterY : joyCenterY) - dead) * NOFACE_JOY_REACH_Y / 1000); // the real reach is full
  int bend = 8192 + dy * 8191 / span;
  bend = constrain(bend, 0, 16383);
  if (mod != lastModCc) {
    lastModCc = mod;
    if (mod == 0) showRest(STICK_SHOW_MOD);
    else showAnalog(STICK_SHOW_MOD, mod, mod * 1000 / 127);
    const uint8_t m[3] = {(uint8_t)(0xB0 | nofaceKeyCh()), 1, (uint8_t)mod};
    sendBytes(m, 3);
  }
  if (nofacePanel.stickLeft == STICK_CC7) {
    // CC7: the ceiling pot sets the value at center, full over is 0.
    const int ceiling = nofacePanel.ceiling127;
    const int vol = expr * ceiling / 127;
    if (vol != lastVolCc) {
      lastVolCc = vol;
      if (expr == 127) showRest(STICK_SHOW_VOL);
      else showAnalog(STICK_SHOW_VOL, vol, vol * 1000 / 127);
      const uint8_t m[3] = {(uint8_t)(0xB0 | nofaceKeyCh()), 7, (uint8_t)vol};
      sendBytes(m, 3);
    }
    lastExprCc = -1;
  } else {
    if (expr != lastExprCc) {
      lastExprCc = expr;
      if (expr == 127) showRest(STICK_SHOW_EXP);
      else showAnalog(STICK_SHOW_EXP, expr, expr * 1000 / 127);
      const uint8_t m[3] = {(uint8_t)(0xB0 | nofaceKeyCh()), 11, (uint8_t)expr};
      sendBytes(m, 3);
    }
    lastVolCc = -1;
  }
  if (lastBend < 0 || abs(bend - lastBend) >= 64 || ((bend == 8192 || bend == 0 || bend == 16383) && bend != lastBend)) {
    lastBend = bend;
    if (bend == 8192) showRest(STICK_SHOW_BEND);
    else showAnalog(STICK_SHOW_BEND, bend - 8192, (uint16_t)(bend * 1000L / 16383));
    const uint8_t m[3] = {(uint8_t)(0xE0 | nofaceKeyCh()), (uint8_t)(bend & 0x7F), (uint8_t)(bend >> 7)};
    sendBytes(m, 3);
  }
  stickResend = false;
  stickPrimed = true;
}

// The two knobs. Velocity knob: the velocity floor (up plays every key at 127), or CC74 on the key channel, Shift + A#3.
// Ceiling knob: CC7 at the stick's center when the stick's other side is CC7. Both show on the screen when turned.
int lastVelShown = -1, lastKnobCc = -1, lastCeilingShown = -1;
void servicePots() {
#if NOFACE_VELOCITY_POT
  const int vel = smoothVel.step(readAvg(NOFACE_VEL_POT_PIN));
  nofacePanel.velPot = (uint16_t)vel;
  if (nofacePanel.knobMode == KNOB_CC) {
    velPotRaw = 0; // velocity as played
    const int cc = hold127(vel, lastKnobCc);
    if (cc != lastKnobCc) {
      lastKnobCc = cc;
      showAnalog(STICK_SHOW_KNOB_CC, cc, cc * 1000 / 127);
      const uint8_t m[3] = {(uint8_t)(0xB0 | nofaceKeyCh()), NOFACE_KNOB_CC, (uint8_t)cc};
      sendBytes(m, 3);
    }
    lastVelShown = -1;
  } else {
    const int shown = hold127(vel, lastVelShown);
    if (shown != lastVelShown) {
      lastVelShown = shown;
      velPotRaw = (uint16_t)(shown * 4095 / 127); // the held value, so velocity never wanders with ADC noise
      showAnalog(STICK_SHOW_VEL, shown * 100 / 127, shown * 1000 / 127);
    }
    lastKnobCc = -1;
  }
#endif
#if NOFACE_CEILING_POT
  const int ceilingRaw = smoothCeiling.step(readAvg(NOFACE_CEILING_POT_PIN));
  nofacePanel.ceilingPot = (uint16_t)ceilingRaw;
  const int ceiling = hold127(ceilingRaw, lastCeilingShown);
  if (ceiling != lastCeilingShown) {
    lastCeilingShown = ceiling;
    nofacePanel.ceiling127 = (uint8_t)ceiling;
    showAnalog(STICK_SHOW_CEILING, ceiling, ceiling * 1000 / 127);
  }
#endif
}
#endif

void scanOnce() {
  for (int bk = 0; bk < 7; bk++) {
    selectStrobe(bk);
    if (bk == 0) {
      for (int mk = 0; mk < 12; mk++) {
        if (!isCell(mk)) continue;
        const bool down = readContact(mk) != cellResting[mk];
        if (down != cellDown[mk]) {
          cellDown[mk] = down;
          onCellEdge(mk, down);
        }
      }
    }
    const uint32_t now = micros();
    for (int position = 0; position < 6; position++) {
      if (bk * 6 + position < NOFACE_KEY_SLOT_OFFSET) continue;
      const int mkA = position * 2, mkB = position * 2 + 1;
      const bool activeA = readContact(mkA) != restingMap[bk][mkA];
      const bool activeB = readContact(mkB) != restingMap[bk][mkB];
      const int activeCount = (activeA ? 1 : 0) + (activeB ? 1 : 0);
      switch (keyState[bk][position]) {
        case KEY_IDLE:
          if (activeCount == 2) {
            noteOn(bk, position, velocityFor(1)); // both contacts in one pass: as hard as can be measured
            keyState[bk][position] = KEY_ON;
          } else if (activeCount == 1) {
            armedAt[bk][position] = now;
            keyState[bk][position] = KEY_ARMED;
          }
          break;
        case KEY_ARMED:
          if (activeCount == 2) {
            noteOn(bk, position, velocityFor(now - armedAt[bk][position]));
            keyState[bk][position] = KEY_ON;
          } else if (activeCount == 0) {
            keyState[bk][position] = KEY_IDLE;
          } else if (now - armedAt[bk][position] > NOFACE_VEL_SLOWEST_US) {
            noteOn(bk, position, velocityFor(NOFACE_VEL_SLOWEST_US));
            keyState[bk][position] = KEY_ON;
          }
          break;
        case KEY_ON:
          if (activeCount == 0) {
            noteOff(bk, position);
            keyState[bk][position] = KEY_IDLE;
          }
          break;
      }
    }
  }
  strobeIdle();
}

// Every ADC read is here, so two tasks never read it at once.
void keybedTask(void *) {
  uint8_t slow = 0;
  uint16_t batteryTicks = 0;
  nofaceBatterySample();
  for (;;) {
    if (nofaceSleepNow) sleepUntilPress();
    scanOnce();
    if (++slow >= 8) { // about every 12 ms
      slow = 0;
      servicePots();
      serviceKeyChannel();
      serviceUsbHold();
#if NOFACE_JOYSTICK
      serviceJoystick();
#endif
      if (++batteryTicks >= 800) { // about every 10 s
        batteryTicks = 0;
        nofaceBatterySample();
      }
    }
    vTaskDelay(1);
  }
}

}  // namespace

void nofaceKeybedStart() {
  {
    Preferences p;
    p.begin("rfkey", true);
    const uint8_t spare = p.getUChar("spare", SPARE_LOOPER);
    nofacePanel.spare = spare < SPARE_COUNT ? spare : SPARE_LOOPER;
    const uint8_t stick = p.getUChar("stick", STICK_CC11);
    nofacePanel.stickLeft = stick < STICK_COUNT ? stick : STICK_CC11;
    nofacePanel.keyChannel = p.getUChar("keych", NOFACE_KEY_CHANNEL) & 0x0F;
    nofacePanel.knobMode = p.getUChar("knob", KNOB_VELOCITY) == KNOB_CC ? KNOB_CC : KNOB_VELOCITY;
    p.end();
  }
  for (int bk = 0; bk < 7; bk++) gpio_hold_dis((gpio_num_t)NOFACE_BK_PINS[bk]); // held LOW through a sleep
  gpio_deep_sleep_hold_dis();
  for (int mk = 0; mk < 12; mk++) if (NOFACE_MK_PINS[mk] <= 21) rtc_gpio_deinit((gpio_num_t)NOFACE_MK_PINS[mk]); // back to plain pins
  for (int bk = 0; bk < 7; bk++) pinMode(NOFACE_BK_PINS[bk], OUTPUT);
  for (int mk = 0; mk < 12; mk++) pinMode(NOFACE_MK_PINS[mk], INPUT_PULLUP);
  strobeIdle();
  delay(5);
  // The untouched matrix. Everything after is a change away from this, so a break contact reads the same as a make contact.
  for (int bk = 0; bk < 7; bk++) {
    selectStrobe(bk);
    for (int mk = 0; mk < 12; mk++) restingMap[bk][mk] = readContact(mk);
  }
  strobeIdle();
  // A panel button rests open, whatever it was doing at power on, so one held while starting never reads backwards.
  for (int mk = 0; mk < 12; mk++) cellResting[mk] = false;
#if NOFACE_JOYSTICK
  analogReadResolution(12);
  { // the stick's rest, averaged at power on
    int sx = 0, sy = 0;
    for (int i = 0; i < 16; i++) { sx += analogRead(NOFACE_JOY_X_PIN); sy += analogRead(NOFACE_JOY_Y_PIN); }
    joyCenterX = sx / 16;
    joyCenterY = sy / 16;
  }
#endif
  xTaskCreatePinnedToCore(keybedTask, "keybed", 4096, nullptr, 2, nullptr, 1);
}

int nofaceKeybedAvailable() { return (int)keyBytes.count(); }
int nofaceKeybedRead() { return keyBytes.pop(); }
bool nofaceKeybedCell(int mk) { return mk >= 0 && mk < 12 && cellDown[mk]; }
bool nofaceFwButtonLevel() { return nofaceKeybedCell(NOFACE_CELL_FW) ? LOW : HIGH; }
bool noface_bt_button_low() { return btHeld; } // Shift + B2

bool nofaceHotkeyPop(uint8_t &type, uint8_t &a, bool &down) {
  if (hotBytes.count() < 3) return false;
  type = (uint8_t)hotBytes.pop();
  a = (uint8_t)hotBytes.pop();
  down = hotBytes.pop() != 0;
  return true;
}

void nofaceKeybedFactoryReset() {
  Preferences p;
  p.begin("rfkey", false);
  p.clear();
  p.end();
  nofacePanel.spare = SPARE_LOOPER;
  nofacePanel.stickLeft = STICK_CC11;
  nofacePanel.keyChannel = NOFACE_KEY_CHANNEL;
  nofacePanel.drum = false;
  nofacePanel.knobMode = KNOB_VELOCITY;
  nofacePanel.spareDirty = false;
  panelChanged();
}

// The lights are 2 (OUT), 3 (USB) and 4 (IN) on the main board. Kept, not shown: the screen shows the looper itself.
void nofaceLedWrite(uint8_t pin, uint8_t level) {
  if (pin == 2) nofacePanel.ledOut = level;
  else if (pin == 3) nofacePanel.ledUsb = level;
  else if (pin == 4) nofacePanel.ledIn = level;
}

void nofaceLooperStatus(uint8_t state, bool overdub, bool paused, uint8_t bars) {
  if (state == nofacePanel.loopState && overdub == nofacePanel.loopOverdub && paused == nofacePanel.loopPaused &&
      bars == nofacePanel.loopBars) return;
  nofacePanel.loopState = state;
  nofacePanel.loopOverdub = overdub;
  nofacePanel.loopPaused = paused;
  nofacePanel.loopBars = bars;
  panelChanged();
}

// Pairing ends the moment a device connects, so a connection up to 5 s after it ended was found by it. A reconnect at power on is not.
uint32_t pairingEndedMs = 0;
bool pairingFound() { return nofacePanel.pairing || (pairingEndedMs && millis() - pairingEndedMs < 5000); }

void nofaceBluetoothStatus(bool pairing, bool deviceConnected) {
  static bool deviceWas = false;
  if (deviceConnected && !deviceWas && pairingFound()) nofaceBluetoothPaired("Phone Or Computer"); // it connected to the keyboard
  deviceWas = deviceConnected;
  if (pairing == nofacePanel.pairing) return;
  if (!pairing) pairingEndedMs = millis() | 1;
  else nofacePanel.lineClearedAtMs = millis();
  nofacePanel.pairing = pairing;
  panelChanged();
}

void nofaceBluetoothPaired(const char *name) {
  if (!pairingFound()) return;
  pairingEndedMs = 0; // one name per pairing
  snprintf(nofacePanel.pairedName, sizeof(nofacePanel.pairedName), "%s", name);
  nofacePanel.pairedAtMs = millis() | 1;
  panelChanged();
}

void nofaceMainStatus(uint16_t bpm, uint16_t bpmNow, uint8_t buttonAction, uint8_t preset) {
  if (bpm == nofacePanel.bpm && bpmNow == nofacePanel.bpmNow && buttonAction == nofacePanel.fwAction && preset == nofacePanel.preset) return;
  nofacePanel.bpm = bpm;
  nofacePanel.bpmNow = bpmNow;
  nofacePanel.fwAction = buttonAction;
  nofacePanel.preset = preset;
  panelChanged();
}
