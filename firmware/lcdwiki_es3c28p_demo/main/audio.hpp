#pragma once

#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_err.h"

namespace audio {

// Set up the ES8311 over I2C, the I2S transmitter and the amplifier enable.
esp_err_t init(i2c_master_bus_handle_t bus);

// Play a short melody on the speaker (about 3.8 s).
esp_err_t play_melody();

}  // namespace audio
