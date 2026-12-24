#pragma once

#include <cstdint>

#include "driver/i2c_master.h"
#include "esp_err.h"

namespace audio {

// Set up the ES8311 over I2C, the full-duplex I2S port and the amplifier enable.
// The microphone hardware is enabled and muted. A background task drains the
// I2S receiver.
esp_err_t init(i2c_master_bus_handle_t bus);

// Mute or unmute the microphone samples (ES8311 register 0x0A, bit 6).
// The ADC and I2S receiver stay on.
esp_err_t set_microphone_muted(bool muted);

// Play a short melody on the speaker (about 3.8 s).
esp_err_t play_melody();

}  // namespace audio
