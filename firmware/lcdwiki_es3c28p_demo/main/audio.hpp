#pragma once

#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_err.h"

namespace audio {

// Set up the ES8311 over I2C, the I2S transmitter and the amplifier enable.
esp_err_t init(i2c_master_bus_handle_t bus);

// Play a sine tone on the speaker for `ms` milliseconds.
esp_err_t play_tone(uint32_t hz, uint32_t ms);

}  // namespace audio
