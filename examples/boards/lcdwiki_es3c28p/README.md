# LCDWIKI ES3C28P board: the 2.8inch IPS ESP32-S3 display with touch

An ESP32-S3 board file for the LCDWIKI 2.8inch IPS ESP32-S3 display module
(ES3C28P): an ILI9341V 240 x 320 IPS screen on SPI, an FT6336G touch
controller on I2C, an ES8311 audio codec on I2S, a WS2812B RGB LED on one
wire, a microSD socket on SDIO and a battery sense divider on GPIO9. The
screen, touch panel and battery are new virtual parts,
[`examples/parts/ili9341`](../../parts/ili9341),
[`examples/parts/ft6336g`](../../parts/ft6336g) and
[`examples/parts/battery`](../../parts/battery); the codec and LED reuse
`examples/parts/es8311` and `examples/parts/ws2812`. The microSD card is the
emulator's built-in `sdcard` device.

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
| | MCLK, BCLK, DOUT, LRCK, DIN | 4, 5, 8, 7, 6 |
| Microphone (LMA2718B381) | MIC1 on the ES8311 (analog) | - |
| Amplifier (FM8002E) | PA enable (SHUTDOWN, low = on) | 1 |
| RGB LED (WS2812B) | DIN | 42 |
| microSD (SDIO, slot 1) | CLK | 38 |
| | CMD | 40 |
| | D0 | 39 |
| | D1 | 41 |
| | D2 | 48 |
| | D3 | 47 |
| Battery sense | BAT_ADC (ADC1 channel 8) | 9 |

GPIO8 is ESP data out to the codec (DSDIN). GPIO6 is ESP data in from the
codec (ASDOUT), as in the LCDWIKI ESP-IDF and Arduino demos. The demo
firmware enables the microphone ADC and I2S receiver, but mutes the ES8311
ADC serial output (register 0x0A bit 6). The codec state shows
`mic-enabled=true mic-muted=true record-hz=16000`. The firmware's
`audio::set_microphone_muted(bool)` function changes the mute.

The LCD reset shares the chip reset pin (CHIP_PU), so it is not wired to the
display part.

The codec entry leaves `PA` out. The `es8311` part takes the amplifier's
enable pin as active high, while the ES3C28P's FM8002E pin 1 is SHUTDOWN,
active low. Leaving `PA` out makes the part treat the amplifier as always on.
The firmware still drives GPIO 1 low (enabled) for the real board.

The microSD socket has no card-detect pin. `board.json` puts the card in
`devices.sd` with `"slot": 1`. Its image is `card.img` in this folder; it is
not in git and the fork `.gitignore` excludes it.

The battery divider has two 200K resistors (R14 and R15), so GPIO9 sees half
the battery voltage. The `battery` part holds that half voltage on the pad,
and the firmware multiplies the reading by 2.

## Run it

Build the five parts (`ili9341`, `ft6336g`, `es8311`, `ws2812`, `battery`)
and copy their `.wasm` files next to this `board.json`. Build the firmware in
`firmware/lcdwiki_es3c28p_demo` (its `README.md` says how) and copy its
`lcdwiki_es3c28p_demo.bin` there too.

Make a FAT card image named `card.img`. From a PowerShell session with
ESP-IDF loaded (`. C:\esp\v6.1.1\esp-idf\export.ps1`), run this in a
temporary folder:

```powershell
mkdir card-root
Set-Content -Path card-root\hello.txt -Value "hello from the ES3C28P card" -Encoding ascii
python C:\esp\v6.1.1\esp-idf\components\fatfs\fatfsgen.py `
    --long_name_support --sector_size 512 --partition_size 4194304 `
    --output_file card.img card-root
```

`--sector_size 512` is needed: `fatfsgen.py` uses 4096-byte sectors by
default, and the SD card in the emulator uses 512-byte sectors.

Copy `card.img` next to `board.json`. Then run:

```sh
esp-emu --chip esp32s3 --firmware lcdwiki_es3c28p_demo.bin \
    --psram-size 8M --cosim-board board.json --control-tcp 127.0.0.1:5556
```

The demo firmware has the test screen from `test-screens/` built in. It
redraws it every 2 s. A tap on the touch panel redraws it at once. It prints
`SCREEN: 1/1 <file>` lines.

## What you can send

One command a line to the control channel, one answer a line:

| Command | Answer |
|---|---|
| `part list` | `ok display touch codec led battery` |
| `part display render` | `ok HEX`: changed rows as RGBA, after the 8-byte header; `ok` alone when nothing changed |
| `part display input redraw` | `ok`: the next `part display render` returns all 320 rows |
| `part display input image-start` | `ok`: starts a picture, 240 x 320 RGB565, high byte first |
| `part display input image:<base64>` | `ok`: adds a base64 chunk of the picture |
| `part display input image-end` | `ok`: shows the whole picture; bad data or another size drops it |
| `part display state` | `ok asleep=false backlight=true format=rgba-rows height=320 invert=true madctl=8 on=true width=240` |
| `part touch state` | `ok in_reset=false touched=false`; while touched: `ok in_reset=false touched=true x=120 y=160` |
| `part touch input tap:120,160` | `ok`: a finger down and up at x=120, y=160 |
| `part touch input down:120,160`, `move:120,160`, `up` | `ok`: a finger held, moved, lifted |
| `part battery state` | `ok battery_mv=3700 adc_mv=1850 ocv_mv=3700 load_ma=0 drop_mv=0 usb_power=false resistance_mohm=150` at the default 3.7 V on battery power |
| `part battery input set:voltage=3.6` | `ok`: sets the open-circuit cell voltage to 3.6 V; state becomes `battery_mv=3600 adc_mv=1800 ocv_mv=3600 load_ma=0 drop_mv=0 usb_power=false resistance_mohm=150` |
| `part battery input set:load-ma=355` | `ok`: sets the system load current (0 to 400 mA); on battery power the terminal voltage drops by load × internal resistance (with the default 150 mΩ: `drop_mv=53 battery_mv=3647 adc_mv=1824`) |
| `part battery input set:resistance-mohm=150` | `ok`: sets the cell internal resistance (0 to 500 mΩ, default 150) |
| `part battery input set:usb-power=<0\|1>` | `ok`: `1` selects USB power, which supplies the system load, so `load_ma=0 drop_mv=0 usb_power=true` and the terminal voltage equals the open-circuit voltage; `0` selects battery power, so the cell carries the stored load again (`usb_power=false`) |
| `part codec state` | `ok amplifier=true level-dbfs=-99 mic-enabled=true mic-muted=true muted=false play-hz=16000 record-hz=16000 tone-hz=0 volume-db=0` after the melody; field order can change |
| `part codec input set:tone-hz=440` | `ok`: sets the microphone test tone; it stays silent while `mic-muted=true` |
| `part codec input set:mic-muted=0` | `ok`: unmutes the microphone (clears ES8311 register 0x0A bit 6); `=1` mutes it again |
| `part clock` | `ok MS`: emulated time |

The render header is four 16-bit little-endian values: first row, row count,
width (240), height (320). Each pixel is red, green, blue, alpha.

To show a PNG from `test-screens/`, keep the emulator running with
`--control-tcp 127.0.0.1:5556` and run this from the fork root:

```sh
python3 scripts/show-es3c28p-screen.py --port 5556 \
    test-screens/01-abc-pm5544-australia-1981.png
```

The tool converts the PNG to RGB565 and sends it in chunks. Add `--check` to
read the frame back and compare it with the PNG. The firmware is not told
about the picture, so the next screen change or tap draws a firmware test
screen over it.

## Build the pieces yourself

- Parts: `examples/parts/ili9341`, `examples/parts/ft6336g` and
  `examples/parts/battery` say how; the builds give `ili9341.wasm`,
  `ft6336g.wasm` and `battery.wasm`.
- Firmware: `firmware/lcdwiki_es3c28p_demo` (ESP-IDF v6.1.1, ESP32-S3,
  C++26).

## Verify everything

From Git Bash in the fork root, one command builds and checks the full stack:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/verify-es3c28p.ps1
```

The script:

- runs `cargo test` and builds the five `.wasm` parts (`ili9341`, `ft6336g`,
  `es8311`, `ws2812`, `battery`);
- runs `scripts/build-firmware.ps1` to build `lcdwiki_es3c28p_demo.bin`;
- makes a temporary 4 MiB `card.img` with `hello.txt`;
- runs `esp-emu` in WSL Debian with `scripts/check-es3c28p-emu.py`.

It exits non-zero if a part or firmware build fails, a `STAGE:` line is
missing or out of order, an LCD frame is wrong, or `tone.wav` is missing or
wrong. It checks all five part states, the test-screen frames (at boot, on
the 2 s timer and on a tap), the loaded-image frame,
touch down and release, the battery voltage change, the LED colour, the SD
mount and file, codec playback, the muted microphone state
(`mic-enabled=true`, `mic-muted=true`, `record-hz=16000`), and the 11 melody
note pitches. The temporary folder is removed at the end.

It needs Windows PowerShell, cargo with `wasm32-unknown-unknown`, ESP-IDF at
`C:\esp\v6.1.1\esp-idf`, and WSL Debian with `python3` and `esp-emu` in
`~/.local/bin` or on PATH.
