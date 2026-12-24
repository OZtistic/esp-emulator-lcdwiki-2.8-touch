#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

namespace lcd {

// Set up SPI, the ILI9341V init sequence and the backlight.
esp_err_t init();

// Decode a zlib-compressed 240 x 320 RGB565 frame (high byte first) into the
// frame buffer and send it to the panel.
esp_err_t show_rgb565(const uint8_t *compressed, std::size_t len);

}  // namespace lcd
