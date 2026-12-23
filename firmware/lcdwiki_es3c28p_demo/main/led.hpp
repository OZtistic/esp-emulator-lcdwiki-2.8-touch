#pragma once

#include <cstdint>

#include "esp_err.h"

namespace led {

// Set up an RMT transmitter on the WS2812B data pin.
esp_err_t init();

// Set the single RGB LED colour and wait until the frame is sent.
esp_err_t set_rgb(uint8_t r, uint8_t g, uint8_t b);

}  // namespace led
