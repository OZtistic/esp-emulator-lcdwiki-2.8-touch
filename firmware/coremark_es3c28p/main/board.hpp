// LCD pins of the LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P), from the
// schematic and the ESP32-S3 IO resource allocation table in docs/.
#pragma once

namespace board {

// ILI9341V LCD, 4-wire SPI, 240 x 320.
inline constexpr int LCD_CS = 10;
inline constexpr int LCD_MOSI = 11;
inline constexpr int LCD_SCK = 12;
inline constexpr int LCD_MISO = 13;
inline constexpr int LCD_DC = 46;
inline constexpr int LCD_BL = 45;  // backlight, high = on

}  // namespace board
