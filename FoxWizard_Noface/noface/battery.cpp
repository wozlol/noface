// The battery level for the screen. NiMH AA cells straight to the sense pin, no divider: 2 cells top out near 2.9 V, under the
// ADC's 3.1 V.

#include <Arduino.h>

#include "noface.h"
#include "noface_config.h"

namespace {

uint32_t shownRgb = 0xFFFFFFFF;

// Rough NiMH curve per cell, resting: 1.40 V full, 1.00 V empty. Flat in the middle, so the steps are wide there.
int percentFromCellMv(int v) {
  static const int pts[][2] = {{1000, 0}, {1100, 10}, {1150, 20}, {1200, 40}, {1250, 60}, {1300, 80}, {1400, 100}};
  if (v <= pts[0][0]) return 0;
  for (int i = 1; i < 7; i++)
    if (v <= pts[i][0]) return pts[i - 1][1] + (pts[i][1] - pts[i - 1][1]) * (v - pts[i - 1][0]) / (pts[i][0] - pts[i - 1][0]);
  return 100;
}

}  // namespace

void nofaceBatterySample() {
  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) sum += analogReadMilliVolts(NOFACE_BAT_PIN);
  nofacePanel.batteryMv = (int16_t)(sum / 16);
}

bool nofaceBattery(int &mv, int &percent) {
  const int v = nofacePanel.batteryMv;
  if (v < NOFACE_BAT_NONE_MV) return false;
  mv = v;
  percent = percentFromCellMv(v / NOFACE_BAT_CELLS);
  return true;
}
