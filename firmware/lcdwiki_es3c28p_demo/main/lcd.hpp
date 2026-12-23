#pragma once

#include "esp_err.h"

namespace lcd {

// Set up SPI, the ILI9341V init sequence and the backlight.
esp_err_t init();

// Fill the frame buffer with colour bars and a border.
void draw_test_pattern();

// Half the width and height of the square marker, in pixels.
constexpr int kMarkerHalf = 7;

// Draw a small target marker at a portrait pixel (0..239, 0..319).
void draw_marker(int x, int y);

// Put the test pattern back over the marker.
void restore_marker(int x, int y);

// Send the whole frame buffer to the panel and wait until it is clocked out.
esp_err_t flush();

// Send only the marker rectangle to the panel and wait until it is clocked out.
esp_err_t flush_marker(int x, int y);

}  // namespace lcd
