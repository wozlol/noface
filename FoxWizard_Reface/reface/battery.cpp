// The board's RGB light shows the battery, like CassiopeiaESP's: green, yellow under 40%, red under 15%, at a third of full
// brightness. NiMH AA cells straight to the sense pin, no divider: 2 cells top out near 2.9 V, under the ADC's 3.1 V.

#include <Arduino.h>

#include "reface.h"
#include "reface_config.h"

namespace {

int batMv = -1;
uint32_t lastSampleMs = 0;
uint32_t shownRgb = 0xFFFFFFFF;

// Rough NiMH curve per cell, resting: 1.40 V full, 1.00 V empty. Flat in the middle, so the steps are wide there.
int percentFromCellMv(int v) {
  static const int pts[][2] = {{1000, 0}, {1100, 10}, {1150, 20}, {1200, 40}, {1250, 60}, {1300, 80}, {1400, 100}};
  if (v <= pts[0][0]) return 0;
  for (int i = 1; i < 7; i++)
    if (v <= pts[i][0]) return pts[i - 1][1] + (pts[i][1] - pts[i - 1][1]) * (v - pts[i - 1][0]) / (pts[i][0] - pts[i - 1][0]);
  return 100;
}

void sample() {
  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) sum += analogReadMilliVolts(REFACE_BAT_PIN);
  batMv = (int)(sum / 16);
}

}  // namespace

bool refaceBattery(int &mv, int &percent) {
  if (batMv < REFACE_BAT_NONE_MV) return false;
  mv = batMv;
  percent = percentFromCellMv(batMv / REFACE_BAT_CELLS);
  return true;
}

// Called by the OLED task every 20 ms. Reads the battery every 10 s and writes the light only when its colour changes.
void refaceBatteryService() {
  const uint32_t now = millis();
  if (batMv < 0 || now - lastSampleMs >= 10000) {
    lastSampleMs = now;
    sample();
  }
  int mv, pct;
  uint8_t r = 0, g = 0;
  if (refaceBattery(mv, pct)) {
    const uint8_t level = REFACE_LED_LEVEL;
    if (pct >= 40) g = level;
    else if (pct >= 15) { r = level; g = (uint8_t)(level * 0.55f); }
    else r = level;
  }
  const uint32_t rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8);
  if (rgb == shownRgb) return;
  shownRgb = rgb;
  rgbLedWrite(REFACE_LED_PIN, r, g, 0);
}
