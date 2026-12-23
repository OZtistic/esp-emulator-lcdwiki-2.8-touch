#pragma once

#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_err.h"

namespace touch {

// Add the FT6336G as an I2C device, reset it and wait until it reports.
esp_err_t init(i2c_master_bus_handle_t bus);

// Read the current single touch point, if any. Coordinates are the panel's
// native portrait 240 x 320, the same orientation as the LCD (MADCTL 0x08).
// The touch controller is polled; its INT pin is not used.
esp_err_t read(bool &touched, uint16_t &x, uint16_t &y);

}  // namespace touch
