#pragma once

#include <cstdint>

#include "esp_err.h"

namespace lcd {

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return static_cast<uint16_t>((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}

// Set up SPI, the ILI9341V init sequence and the backlight.
esp_err_t init();

// Drawing calls change the RAM frame buffer. Call flush() to show them.
void fill_screen(uint16_t colour);
void fill_rect(int x0, int y0, int x1, int y1, uint16_t colour);
void draw_rect(int x0, int y0, int x1, int y1, uint16_t colour);
int text_width(const char* text, int scale);
void draw_text(int x, int y, const char* text, uint16_t colour, int scale);
void draw_text_centered(int y, const char* text, uint16_t colour, int scale);

// Send the whole frame buffer to the panel and wait until it is clocked out.
esp_err_t flush();

}  // namespace lcd
