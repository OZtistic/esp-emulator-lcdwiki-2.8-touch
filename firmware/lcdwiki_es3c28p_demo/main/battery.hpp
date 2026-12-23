#pragma once

#include <cstdint>

#include "esp_err.h"

namespace battery {

// Set up the ADC on GPIO9 (ADC1 channel 8) with curve-fitting calibration.
esp_err_t init();

// Read the battery sense pad and scale it by the board divider. Both values
// are in millivolts: `adc_mv` on GPIO9 and `battery_mv` at BAT+.
esp_err_t read(uint32_t &adc_mv, uint32_t &battery_mv);

}  // namespace battery
