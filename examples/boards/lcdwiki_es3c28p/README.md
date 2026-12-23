# LCDWIKI ES3C28P board: the 2.8inch IPS ESP32-S3 display with touch

An ESP32-S3 board file for the LCDWIKI 2.8inch IPS ESP32-S3 display module
(ES3C28P): an ILI9341V 240 x 320 IPS screen on SPI, an FT6336G touch
controller on I2C, an ES8311 audio codec on I2S and a WS2812B RGB LED on one
wire. The screen and the touch panel are new virtual parts,
[`examples/parts/ili9341`](../../parts/ili9341) and
[`examples/parts/ft6336g`](../../parts/ft6336g); the codec and LED reuse
`examples/parts/es8311` and `examples/parts/ws2812`.

## Pins

From the LCDWIKI schematic and the ESP32-S3 IO resource allocation table in
`docs/`.

| Part | Pin | GPIO |
|---|---|---|
| Display (ILI9341V) | CS | 10 |
| | MOSI | 11 |
| | SCK | 12 |
| | MISO | 13 |
| | DC / RS | 46 |
| | BL (backlight, high = on) | 45 |
| Touch (FT6336G) | SCL | 15 |
| | SDA | 16 |
| | INT | 17 |
| | RST | 18 |
| Codec (ES8311, addr 0x18) | SCL, SDA | 15, 16 |
| | MCLK, BCLK, DOUT, LRCK, DIN | 4, 5, 6, 7, 8 |
| Amplifier (FM8002E) | PA enable (SHUTDOWN, low = on) | 1 |
| RGB LED (WS2812B) | DIN | 42 |

The LCD reset shares the chip reset pin (CHIP_PU), so it is not wired to the
display part.

The codec entry leaves `PA` out. The `es8311` part takes the amplifier's
enable pin as active high, while the ES3C28P's FM8002E pin 1 is SHUTDOWN,
active low. Leaving `PA` out makes the part treat the amplifier as always on.
The firmware still drives GPIO 1 low (enabled) for the real board.

## Run it

Build the four parts (`ili9341`, `ft6336g`, `es8311`, `ws2812`) and copy
their `.wasm` files next to this `board.json`. Build the firmware in
`firmware/lcdwiki_es3c28p_demo` (its `README.md` says how) and copy its
`lcdwiki_es3c28p_demo.bin` there too. Then run:

```sh
esp-emu --chip esp32s3 --firmware lcdwiki_es3c28p_demo.bin \
    --psram-size 8M --cosim-board board.json --control-tcp 127.0.0.1:5556
```

## What you can send

One command a line to the control channel, one answer a line:

| Command | Answer |
|---|---|
| `part list` | `ok display touch codec led` |
| `part display render` | `ok HEX`: changed rows as RGBA, after the 8-byte header; `ok` alone when nothing changed |
| `part display state` | `ok asleep=false backlight=true format=rgba-rows height=320 invert=true madctl=8 on=true width=240` |
| `part touch state` | `ok in_reset=false touched=false` |
| `part touch input tap:120,160` | `ok`: a finger down and up at x=120, y=160 |
| `part touch input down:120,160`, `move:120,160`, `up` | `ok`: a finger held, moved, lifted |
| `part clock` | `ok MS`: emulated time |

The render header is four 16-bit little-endian values: first row, row count,
width (240), height (320). Each pixel is red, green, blue, alpha.

## Build the pieces yourself

- Parts: `examples/parts/ili9341` and `examples/parts/ft6336g` say how; the
  builds give `ili9341.wasm` and `ft6336g.wasm`.
- Firmware: `firmware/lcdwiki_es3c28p_demo` (ESP-IDF v6.1.1, ESP32-S3,
  C++26).
