// The keybed: the matrix scan and velocity of ~/Projects/reface_jr/arduino/reface_jr (confirmed on hardware), as a task. Its notes
// are MIDI bytes on channel 1 that the main brain reads as its TRS/DIN input, so Patchling routes the keys as "TRS/DIN In".

#include <Arduino.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <Preferences.h>

#include "reface.h"
#include "reface_config.h"
#include "reface_pipe.h"
#include "hotkeys.h"

RefacePanel refacePanel = {0, SPARE_LOOPER, SHIFT_OFF, 0xFF, 0, 0, false, STICK_CC11, 0, 0, 0, 0, -1, 0,
                            0, 0, 0, 0, false, false, 0, 0, 120, 0, -2, false, REFACE_KEY_CHANNEL, 0, 0, 0, false}; // in field order

namespace {

RefaceRing<1024> keyBytes; // keybed task writes, the main loop reads
RefaceRing<128> hotBytes;  // Shift + key actions, 3 bytes each: type, a, down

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

void panelChanged() { refacePanel.changes = refacePanel.changes + 1; }

void showShift() {
  refacePanel.shift = shiftLocked ? SHIFT_LOCKED : shiftHeld ? SHIFT_HELD : SHIFT_OFF;
  if (refacePanel.shift == SHIFT_OFF) refacePanel.guidePage = 0; // the Guide starts at C2 next time
  panelChanged();
}

void strobeIdle() {
  for (int bk = 0; bk < 7; bk++) digitalWrite(REFACE_BK_PINS[bk], HIGH);
}

void selectStrobe(int bk) {
  strobeIdle();
  digitalWrite(REFACE_BK_PINS[bk], LOW);
  delayMicroseconds(REFACE_STROBE_SETTLE_US);
}

bool readContact(int mk) { return digitalRead(REFACE_MK_PINS[mk]) == LOW; }

int noteNumber(int bk, int position) {
  const int slot = bk * 6 + position;
  if (slot < REFACE_KEY_SLOT_OFFSET) return -1;
  return REFACE_LOWEST_NOTE + slot - REFACE_KEY_SLOT_OFFSET;
}

// A whole message goes in or none of it, so the main brain never reads half a note.
void sendBytes(const uint8_t *b, uint8_t n) {
  if (keyBytes.space() < n) return;
  for (uint8_t i = 0; i < n; ++i) keyBytes.push(b[i]);
}

#if REFACE_VELOCITY_POT
uint16_t velPotRaw = 0;
#endif

int velocityFor(uint32_t dt) {
  if (dt < 1) dt = 1;
  int v = (int)lroundf(REFACE_VEL_CALIBRATION - 100.0f * log10f((float)dt));
  if (v > 127) v = 127;
  if (v < 1) v = 1;
#if REFACE_VELOCITY_POT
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
  const uint8_t m[3] = {(uint8_t)(0xB0 | (refacePanel.keyChannel & 0x0F)), 64, (uint8_t)(down ? 127 : 0)};
  sendBytes(m, 3);
}

void hotkey(int k, bool down) {
  if (k < 0 || k >= 37) return;
  const RefaceHotkey &h = REFACE_HOTKEYS[k];
  switch (h.kind) {
    case HK_MAIN: mainAction(h.type, h.a, down); break;
    case HK_OCT_DOWN: if (down && refacePanel.octave > -2) refacePanel.octave = refacePanel.octave - 1; break;
    case HK_OCT_UP: if (down && refacePanel.octave < 2) refacePanel.octave = refacePanel.octave + 1; break;
    case HK_SPARE_NEXT:
      if (down) {
        if (refacePanel.sustainOn) { refacePanel.sustainOn = false; sendSustain(false); } // the pedal never stays down
        refacePanel.spare = (refacePanel.spare + 1) % SPARE_COUNT;
        refacePanel.spareDirty = true;
      }
      break;
    case HK_BLUETOOTH: btHeld = down; break;
    case HK_KEY_CH_DOWN:
    case HK_KEY_CH_UP:
      if (down) {
        refacePanel.keyChannel = (uint8_t)((refacePanel.keyChannel + (h.kind == HK_KEY_CH_UP ? 1 : 15)) & 0x0F);
        refacePanel.spareDirty = true; // saved with the Spare job
      }
      break;
    case HK_USB_ROLE: // a quick press: the next Guide page. Held 2 s: the USB port, see serviceUsbHold
      if (down) {
        usbHoldAt = millis() | 1;
        refacePanel.usbHolding = true;
      } else {
        if (usbHoldAt) refacePanel.guidePage = (refacePanel.guidePage + 1) % 3; // let go before the switch
        usbHoldAt = 0;
        refacePanel.usbHolding = false;
      }
      panelChanged();
      break;
    case HK_STICK_LEFT:
      if (down) {
        refacePanel.stickLeft = (refacePanel.stickLeft + 1) % STICK_COUNT;
        refacePanel.spareDirty = true;
      }
      break;
    default: break;
  }
  if (down && h.kind != HK_NONE) {
    refacePanel.lastKey = (uint8_t)k;
    refacePanel.lastAtMs = millis();
  }
  panelChanged();
}

void noteOn(int bk, int position, int velocity) {
  const int key = noteNumber(bk, position);
  if (key < 0) return;
  if (shiftOn()) {
    keyHot[bk][position] = true;
    shiftUsed = true;
    hotkey(key - REFACE_LOWEST_NOTE, true);
    return;
  }
  keyHot[bk][position] = false;
  const int note = constrain(key + 12 * refacePanel.octave, 0, 127);
  sentNote[bk][position] = (uint8_t)note;
  const uint8_t ch = refacePanel.keyChannel & 0x0F;
  sentChannel[bk][position] = ch;
  const uint8_t m[3] = {(uint8_t)(0x90 | ch), (uint8_t)note, (uint8_t)velocity};
  sendBytes(m, 3);
}

void noteOff(int bk, int position) {
  const int key = noteNumber(bk, position);
  if (key < 0) return;
  if (keyHot[bk][position]) {
    keyHot[bk][position] = false;
    hotkey(key - REFACE_LOWEST_NOTE, false);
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
    } else if (shiftTapAt && now - shiftTapAt < REFACE_SHIFT_DOUBLE_MS) {
      shiftLocked = true;
      shiftSwallow = true;
    }
    shiftTapAt = 0;
  } else {
    shiftHeld = false;
    if (!shiftSwallow && !shiftUsed && now - shiftPressAt < REFACE_SHIFT_TAP_MS) shiftTapAt = now | 1;
    shiftSwallow = false;
  }
  showShift();
}

void onSpare(bool down) {
  if (down) spareDownJob = refacePanel.spare;
  switch (spareDownJob) {
    case SPARE_LOOPER: mainAction(REFACE_ACT_LOOPER, REFACE_LOOP_BUTTON, down); break;
    case SPARE_SUSTAIN: sendSustain(down); break;
    case SPARE_SUSTAIN_TOGGLE:
      if (down) {
        refacePanel.sustainOn = !refacePanel.sustainOn;
        sendSustain(refacePanel.sustainOn);
      }
      break;
  }
}

void showButton(uint8_t which) {
  refacePanel.lastKey = which;
  refacePanel.lastAtMs = millis();
  panelChanged();
}

void onCellEdge(int mk, bool down) {
  if (mk == REFACE_CELL_SHIFT) onShift(down);
  if (mk == REFACE_CELL_SPARE) onSpare(down);
  if (down && mk == REFACE_CELL_SPARE) showButton(REFACE_SHOW_SPARE);
  if (down && mk == REFACE_CELL_FW) showButton(REFACE_SHOW_FW);
}

bool isCell(int mk) {
  return mk >= 0 && (mk == REFACE_CELL_FW || mk == REFACE_CELL_SHIFT || mk == REFACE_CELL_SPARE);
}

#if REFACE_JOYSTICK
// Center is read at start. A change is sent only when it moves past a small step, so a resting stick sends nothing.
int joyCenterX = 2048, joyCenterY = 2048;
int lastModCc = -1, lastExprCc = -1, lastVolCc = -1, lastBend = -1;
bool stickResend = false; // the stick's values go out again on a new key channel, not a move, so the screen keeps "Key Ch"

// Shift + B3 held 2 s: the USB port switches between Device (a computer, flashing) and Host (a USB keyboard or synth plugged in),
// saved where Patchling's USB Port setting keeps it, and the keyboard restarts as the other kind. Factory Reset makes it Device.
void serviceUsbHold() {
  if (!usbHoldAt || millis() - usbHoldAt < REFACE_USB_HOLD_MS) return;
  usbHoldAt = 0;
  refacePanel.usbHolding = false;
  const bool toHost = refaceUsbIsDevice();
  refacePanel.usbSwitching = toHost ? 2 : 1;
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
  const uint8_t ch = refacePanel.keyChannel & 0x0F;
  if (ch == servedChannel) return;
  if (servedChannel == 0xFF) { servedChannel = ch; return; } // power on: nothing was sent yet
  const uint8_t pedalUp[3] = {(uint8_t)(0xB0 | servedChannel), 64, 0};
  const uint8_t bendCenter[3] = {(uint8_t)(0xE0 | servedChannel), 0x00, 0x40};
  sendBytes(pedalUp, 3);
  sendBytes(bendCenter, 3);
  servedChannel = ch;
  lastModCc = lastExprCc = lastVolCc = lastBend = -1;
  stickResend = true;
  if (refacePanel.sustainOn) sendSustain(true);
}

// What the stick sends, on the screen for 2 s after it last moved. Not at power on, when every value goes out once.
bool stickPrimed = false;
void showStick(uint8_t what, int value) {
  if (!stickPrimed || stickResend) return;
  refacePanel.stickWhat = what;
  refacePanel.stickValue = (int16_t)value;
  refacePanel.lastKey = REFACE_SHOW_STICK;
  refacePanel.lastAtMs = millis();
  panelChanged();
}

void serviceJoystick() {
  const int rawX = analogRead(REFACE_JOY_X_PIN);
  const int y = analogRead(REFACE_JOY_Y_PIN);
  refacePanel.joyX = (uint16_t)rawX;
  refacePanel.joyY = (uint16_t)y;
  const int dead = 80;
  // How far past the dead zone each way, 0-127, from the raw ends. Mirroring swaps the two sides, so both still reach full.
  const int high = rawX > joyCenterX + dead ? (rawX - joyCenterX - dead) * 127 / max(1, 4095 - joyCenterX - dead) : 0;
  const int low = rawX < joyCenterX - dead ? (joyCenterX - dead - rawX) * 127 / max(1, joyCenterX - dead) : 0;
  int mod = REFACE_JOY_X_INVERT ? low : high;
  int expr = 127 - (REFACE_JOY_X_INVERT ? high : low);
  mod = constrain(mod, 0, 127);
  expr = constrain(expr, 0, 127);
  int dy = y - joyCenterY;
  if (abs(dy) < dead) dy = 0;
  else dy += dy > 0 ? -dead : dead;
  if (!REFACE_JOY_Y_INVERT) dy = -dy; // down raises the pitch
  const int span = max(1, (dy > 0 ? 4095 - joyCenterY : joyCenterY) - dead);
  int bend = 8192 + dy * 8191 / span;
  bend = constrain(bend, 0, 16383);
  if (mod != lastModCc) {
    lastModCc = mod;
    showStick(STICK_SHOW_MOD, mod);
    const uint8_t m[3] = {(uint8_t)(0xB0 | (refacePanel.keyChannel & 0x0F)), 1, (uint8_t)mod};
    sendBytes(m, 3);
  }
  if (refacePanel.stickLeft == STICK_CC7) {
    // CC7: the ceiling pot sets the value at center, full left is 0. Pot readings move in steps of 2 to keep a resting pot quiet.
#if REFACE_CEILING_POT
    const int ceiling = refacePanel.ceilingPot * 127 / 4095;
#else
    const int ceiling = 127;
#endif
    const int vol = expr * ceiling / 127;
    if (lastVolCc < 0 || (vol != lastVolCc && (abs(vol - lastVolCc) >= 2 || vol == 0 || vol == ceiling))) {
      lastVolCc = vol;
      showStick(STICK_SHOW_VOL, vol);
      const uint8_t m[3] = {(uint8_t)(0xB0 | (refacePanel.keyChannel & 0x0F)), 7, (uint8_t)vol};
      sendBytes(m, 3);
    }
    lastExprCc = -1;
  } else {
    if (expr != lastExprCc) {
      lastExprCc = expr;
      showStick(STICK_SHOW_EXP, expr);
      const uint8_t m[3] = {(uint8_t)(0xB0 | (refacePanel.keyChannel & 0x0F)), 11, (uint8_t)expr};
      sendBytes(m, 3);
    }
    lastVolCc = -1;
  }
  if (lastBend < 0 || abs(bend - lastBend) >= 32 || (bend == 8192 && lastBend != 8192)) {
    lastBend = bend;
    showStick(STICK_SHOW_BEND, bend - 8192);
    const uint8_t m[3] = {(uint8_t)(0xE0 | (refacePanel.keyChannel & 0x0F)), (uint8_t)(bend & 0x7F), (uint8_t)(bend >> 7)};
    sendBytes(m, 3);
  }
  stickResend = false;
  stickPrimed = true;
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
      if (bk * 6 + position < REFACE_KEY_SLOT_OFFSET) continue;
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
          } else if (now - armedAt[bk][position] > REFACE_VEL_SLOWEST_US) {
            noteOn(bk, position, velocityFor(REFACE_VEL_SLOWEST_US));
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
  refaceBatterySample();
  for (;;) {
    scanOnce();
    if (++slow >= 8) { // about every 12 ms
      slow = 0;
#if REFACE_VELOCITY_POT
      velPotRaw = (uint16_t)analogRead(REFACE_VEL_POT_PIN);
      refacePanel.velPot = velPotRaw;
#endif
#if REFACE_CEILING_POT
      refacePanel.ceilingPot = (uint16_t)analogRead(REFACE_CEILING_POT_PIN);
#endif
      serviceKeyChannel();
      serviceUsbHold();
#if REFACE_JOYSTICK
      serviceJoystick();
#endif
      if (++batteryTicks >= 800) { // about every 10 s
        batteryTicks = 0;
        refaceBatterySample();
      }
    }
    vTaskDelay(1);
  }
}

}  // namespace

void refaceKeybedStart() {
  {
    Preferences p;
    p.begin("rfkey", true);
    const uint8_t spare = p.getUChar("spare", SPARE_LOOPER);
    refacePanel.spare = spare < SPARE_COUNT ? spare : SPARE_LOOPER;
    const uint8_t stick = p.getUChar("stick", STICK_CC11);
    refacePanel.stickLeft = stick < STICK_COUNT ? stick : STICK_CC11;
    refacePanel.keyChannel = p.getUChar("keych", REFACE_KEY_CHANNEL) & 0x0F;
    p.end();
  }
  for (int bk = 0; bk < 7; bk++) pinMode(REFACE_BK_PINS[bk], OUTPUT);
  for (int mk = 0; mk < 12; mk++) pinMode(REFACE_MK_PINS[mk], INPUT_PULLUP);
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
#if REFACE_JOYSTICK
  analogReadResolution(12);
  joyCenterX = analogRead(REFACE_JOY_X_PIN);
  joyCenterY = analogRead(REFACE_JOY_Y_PIN);
#endif
  xTaskCreatePinnedToCore(keybedTask, "keybed", 4096, nullptr, 2, nullptr, 1);
}

int refaceKeybedAvailable() { return (int)keyBytes.count(); }
int refaceKeybedRead() { return keyBytes.pop(); }
bool refaceKeybedCell(int mk) { return mk >= 0 && mk < 12 && cellDown[mk]; }
bool refaceFwButtonLevel() { return refaceKeybedCell(REFACE_CELL_FW) ? LOW : HIGH; }
bool reface_bt_button_low() { return btHeld; } // Shift + B2

bool refaceHotkeyPop(uint8_t &type, uint8_t &a, bool &down) {
  if (hotBytes.count() < 3) return false;
  type = (uint8_t)hotBytes.pop();
  a = (uint8_t)hotBytes.pop();
  down = hotBytes.pop() != 0;
  return true;
}

void refaceKeybedFactoryReset() {
  Preferences p;
  p.begin("rfkey", false);
  p.clear();
  p.end();
  refacePanel.spare = SPARE_LOOPER;
  refacePanel.stickLeft = STICK_CC11;
  refacePanel.keyChannel = REFACE_KEY_CHANNEL;
  refacePanel.spareDirty = false;
  panelChanged();
}

// The lights are 2 (OUT), 3 (USB) and 4 (IN) on the main board. Kept, not shown: the screen shows the looper itself.
void refaceLedWrite(uint8_t pin, uint8_t level) {
  if (pin == 2) refacePanel.ledOut = level;
  else if (pin == 3) refacePanel.ledUsb = level;
  else if (pin == 4) refacePanel.ledIn = level;
}

void refaceLooperStatus(uint8_t state, bool overdub, bool paused, uint8_t bars) {
  if (state == refacePanel.loopState && overdub == refacePanel.loopOverdub && paused == refacePanel.loopPaused &&
      bars == refacePanel.loopBars) return;
  refacePanel.loopState = state;
  refacePanel.loopOverdub = overdub;
  refacePanel.loopPaused = paused;
  refacePanel.loopBars = bars;
  panelChanged();
}

void refaceMainStatus(uint16_t bpm, uint8_t buttonAction) {
  if (bpm == refacePanel.bpm && buttonAction == refacePanel.fwAction) return;
  refacePanel.bpm = bpm;
  refacePanel.fwAction = buttonAction;
  panelChanged();
}
