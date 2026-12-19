#pragma once

// What the Bluetooth side's code needs from the keyboard build. Included before its namespace opens, see build_noface.sh.

#include "../noface/noface_pipe.h"

bool noface_bt_button_low(); // the Bluetooth button's cell in the keybed matrix is pressed
