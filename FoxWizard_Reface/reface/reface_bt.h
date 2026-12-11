#pragma once

// What the Bluetooth side's code needs from the keyboard build. Included before its namespace opens, see build_reface.sh.

#include "../reface/reface_pipe.h"

bool reface_bt_button_low(); // the Bluetooth button's cell in the keybed matrix is pressed
