# LCDWIKI ES3C28P demo firmware

ESP-IDF v6.1.1 demo for the LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P),
written in C++26 (the ESP-IDF default for chip targets).

## What it does

1. Sets up the ILI9341V panel over SPI: software reset, the vendor init list
   from `docs/ILI9341V_Init.txt`, MADCTL `0x08` (portrait, 240 x 320, BGR),
   RGB565, display on, backlight on. Draws colour bars and a white border.
2. Sets up the FT6336G on I2C (address 0x38), pulses its reset pin and waits.
3. Sets up the ES8311 codec on I2C (address 0x18), the I2S transmitter
   (16 kHz, 32-bit stereo slots) and the FM8002E enable pin (GPIO 1, low =
   amplifier on). Plays a 440 Hz sine tone for 300 ms.
4. Drives the WS2812B LED on GPIO 42 through RMT: dim green.
5. Polls the touch panel every 20 ms. A touch prints `TOUCH: x=.. y=..` and
   draws a marker at that pixel; releasing prints `TOUCH: released` and
   redraws the test pattern.

## Output

```
STAGE: boot
STAGE: display ready
STAGE: touch ready
STAGE: audio ready
STAGE: led ready
STAGE: led set
STAGE: tone done
STAGE: ready
TOUCH: x=120 y=160
TOUCH: released
```

## Files

| File | What it holds |
|---|---|
| `main/board.hpp` | Pin map of the ES3C28P. |
| `main/lcd.cpp` | SPI bus, panel IO, init list, test pattern, markers, frame flush. |
| `main/touch.cpp` | FT6336G reset and touch report reads. |
| `main/audio.cpp` | ES8311 setup, I2S tone. |
| `main/led.cpp` | WS2812B RMT encoder. |
| `main/main.cpp` | Startup order and the touch loop. |
| `sdkconfig.defaults` | 16 MB flash, 8 MB octal PSRAM, 240 MHz CPU, 1 kHz tick. |

## Build

From Git Bash, in the fork root:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/build-firmware.ps1
```

The script clears `MSYSTEM`/`MSYS`, sources `C:\esp\v6.1.1\esp-idf\export.ps1`,
runs `idf.py build` and `idf.py merge-bin -o merged_flash.bin`, then copies
`build/merged_flash.bin` to `lcdwiki_es3c28p_demo.bin` here.

## Run in the emulator

Copy `lcdwiki_es3c28p_demo.bin`, `board.json` and the four part `.wasm` files
into one folder, then:

```sh
esp-emu --chip esp32s3 --firmware lcdwiki_es3c28p_demo.bin \
    --psram-size 8M --cosim-board board.json --control-tcp 127.0.0.1:5556
```

## Notes

- Portrait orientation: MADCTL `0x08` makes the LCD 240 x 320, and the touch
  controller's native 240 x 320 coordinates are used 1:1.
- The ES8311 register setup is minimal (reset, DAC unmute, 0 dB). The
  emulator codec part needs only that; a real board may need the full ES8311
  clock and analog setup from the vendor demo.
- The amplifier's enable pin is active low on the board. The emulator's
  `es8311` part reads its `PA` pin as active high, so `board.json` leaves it
  out.
