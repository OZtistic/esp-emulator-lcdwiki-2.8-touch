#pragma once

#include "esp_err.h"

namespace screens {

// Number of test screens built into the firmware.
int count();

// Decode screen `index` (0-based) into the frame buffer and send it to the
// panel. Prints SCREEN: <n>/<count> <file> on success.
esp_err_t show(int index);

}  // namespace screens
