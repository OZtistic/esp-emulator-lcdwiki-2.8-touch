// Pin map of the LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P), from the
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

// FT6336G touch controller and ES8311 codec share I2C on these pins.
inline constexpr int I2C_SCL = 15;
inline constexpr int I2C_SDA = 16;
inline constexpr int TOUCH_INT = 17;
inline constexpr int TOUCH_RST = 18;
inline constexpr int TOUCH_ADDR = 0x38;

// ES8311 codec.
inline constexpr int CODEC_ADDR = 0x18;
inline constexpr int I2S_MCLK = 4;
inline constexpr int I2S_BCLK = 5;
inline constexpr int I2S_DOUT = 6;
inline constexpr int I2S_LRCK = 7;
inline constexpr int I2S_DIN = 8;
inline constexpr int PA_ENABLE = 1;  // FM8002E SHUTDOWN, low = amplifier on

// WS2812B RGB LED.
inline constexpr int RGB_LED = 42;

}  // namespace board
