# LCDWIKI ES3C28P demo firmware

ESP-IDF v6.1.1 demo for the LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P),
written in C++26 (the ESP-IDF default for chip targets).

## What it does

1. Sets up the ILI9341V panel over SPI: software reset, the vendor init list
   from `docs/ILI9341V_Init.txt`, MADCTL `0x08` (portrait, 240 x 320, BGR),
   RGB565, display on, backlight on. Draws colour bars and a white border.
2. Sets up the FT6336G on I2C (address 0x38), pulses its reset pin and waits.
3. Sets up the ES8311 codec on I2C (address 0x18), the full-duplex I2S port
   (16 kHz, 32-bit stereo slots), the FM8002E enable pin (GPIO 1, low =
   amplifier on) and the microphone. The microphone ADC and receiver (GPIO 6)
   are on, but the ES8311 ADC serial output mute keeps them silent. A
   background task reads and discards the I2S receiver samples, so the
   receive path never backs up. Plays a short melody of about 3.8 s.
4. Drives the WS2812B LED on GPIO 42 through RMT: dim green.
5. Mounts the microSD card's FAT filesystem on `/sdcard` over the SDMMC host
   (slot 1, 4-bit: CLK 38, CMD 40, D0 39, D1 41, D2 48, D3 47). Prints the
   card size and the files in the root folder. With no card it prints
   `SD: no card (...)` and continues.
6. Reads the battery sense on GPIO9 (ADC1 channel 8, 12 dB, curve-fitting
   calibration), multiplies by the board divider 2 and prints
   `BATTERY: adc_mv=.. battery_mv=..`. The main loop reads it again every
   5 s and prints when the value changes.
7. Polls the touch panel every 20 ms. A touch prints `TOUCH: x=.. y=..` and
   draws a 15 x 15 marker at that pixel; drags restore the old marker
   rectangle and draw the new one, so no trail remains. Releasing prints
   `TOUCH: released` and restores only the marker rectangle. The touch report
   is read in one I2C transfer. The panel is flushed in rectangles of up to
   64 x 64 pixels with window commands; larger rectangles use a full flush.

## Output

```
STAGE: boot
STAGE: display ready
STAGE: touch ready
STAGE: audio ready
STAGE: led ready
STAGE: led set
STAGE: tone done
SD: mounted 4 MiB
SD: file hello.txt
STAGE: sd ready
BATTERY: adc_mv=1850 battery_mv=3700
STAGE: battery ready
STAGE: ready
TOUCH: x=120 y=160
TOUCH: released
BATTERY: adc_mv=1800 battery_mv=3600
```

The last line appears after `part battery input set:voltage=3.6` on the
control channel.

## Files

| File | What it holds |
|---|---|
| `main/board.hpp` | Pin map of the ES3C28P. |
| `main/lcd.cpp` | SPI bus, panel IO, init list, test pattern, markers, frame flush. |
| `main/touch.cpp` | FT6336G reset and touch report reads. |
| `main/audio.cpp` | ES8311 setup, microphone mute control, I2S melody. |
| `main/led.cpp` | WS2812B RMT encoder. |
| `main/storage.cpp` | microSD mount over SDMMC and root folder listing. |
| `main/battery.cpp` | Battery sense ADC setup, calibration, divider scaling. |
| `main/main.cpp` | Startup order, touch loop and battery reads. |
| `sdkconfig.defaults` | 16 MB flash, 8 MB octal PSRAM, 240 MHz CPU, 1 kHz tick. |

## Build

From Git Bash, in the fork root:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/build-firmware.ps1
```

The script clears `MSYSTEM`/`MSYS`, sources `C:\esp\v6.1.1\esp-idf\export.ps1`,
runs `idf.py build` and `idf.py merge-bin -o merged_flash.bin`, then copies
`build/merged_flash.bin` to `lcdwiki_es3c28p_demo.bin` here.

## Verify everything

From Git Bash, in the fork root:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/verify-es3c28p.ps1
```

This builds and tests the five parts, builds this firmware, makes a
temporary card image, and runs the emulator checks in WSL Debian. It fails
on build errors, missing or out-of-order `STAGE:` lines, bad LCD frames and
bad audio. See the board README for the checked items.

## Run in the emulator

Copy `lcdwiki_es3c28p_demo.bin`, `board.json`, the five part `.wasm` files
(`ili9341`, `ft6336g`, `es8311`, `ws2812`, `battery`) and a FAT card image
`card.img` into one folder. The board README says how to make `card.img`.
Then:

```sh
esp-emu --chip esp32s3 --firmware lcdwiki_es3c28p_demo.bin \
    --psram-size 8M --cosim-board board.json --control-tcp 127.0.0.1:5556
```

## Notes

- Portrait orientation: MADCTL `0x08` makes the LCD 240 x 320, and the touch
  controller's native 240 x 320 coordinates are used 1:1.
- The ES8311 setup follows Espressif's `esp_codec_dev` driver: slave I2S,
  MCLK 4.096 MHz (256 x 16 kHz), 32-bit I2S words, DAC playback at 0 dB,
  and the ADC/microphone on with `SDP_OUT_MUTE` (register 0x0A bit 6) set.
  `audio::set_microphone_muted(bool)` changes the bit. The task `audio_rx`
  reads the I2S receiver and discards the samples while it runs. The
  emulator codec part models the DAC mute and volume and the ADC serial port
  mute; the other writes are harmless there.
- The amplifier's enable pin is active low on the board. The emulator's
  `es8311` part reads its `PA` pin as active high, so `board.json` leaves it
  out.
- The SDMMC driver prints `input line delay not supported, fallback to 0
  delay` at 20 MHz. It is harmless.
- `card.img` is not committed; the fork `.gitignore` excludes it.
