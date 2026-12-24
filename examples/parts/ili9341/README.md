# ILI9341: an example part that draws a colour screen

A virtual 240 x 320 IPS panel driven by an ILI9341V over 4-wire SPI, written
in Rust. It is the screen of the LCDWIKI 2.8inch IPS ESP32-S3 display module
(ES3C28P). Firmware drives it with `esp_lcd`'s SPI panel IO, and a page or a
script reads back what the screen shows.

## What it models

Each transfer on the panel's chip select carries either a command byte or
data, chosen by the D/C pin as it was clocked (`pin_levels` in the transfer).
The command list and the reset timing follow LCDWIKI's `ILI9341V_Init.txt`.

| Command | What it does |
|---|---|
| `01h` | Software reset: asleep, off, a black frame buffer. |
| `10h`, `11h` | Sleep in, sleep out. |
| `28h`, `29h` | Display off, on. The panel is dark while off or asleep. |
| `20h`, `21h` | Invert off, invert on. Kept in `state`; colours are shown as written, because the ES3C28P's IPS glass shows memory colours as written after the vendor init's `21h`. |
| `2Ah`, `2Bh` | The column and row window. |
| `2Ch`, `3Ch` | Memory write and its continuation: pixels into the window. |
| `3Ah` | Pixel format: RGB565 (2 bytes) or RGB666/RGB888 (3 bytes). |
| `36h` | MADCTL: MV exchanges row and column, MX and MY mirror, so the four
rotations land in the panel's native portrait frame buffer. |

The backlight pin (`BL`) is watched: the panel is dark while it is low, and
lights with what its memory holds when it goes high.

## What it shows and draws

`render` hands out the rows that changed since the last call: an 8-byte
header (first row, row count, width, height, each 16 bits little-endian),
then those rows as RGBA, top to bottom, in the panel's native 240 x 320
portrait orientation. With nothing changed it hands out nothing. `state`
shows `on`, `asleep`, `backlight`, `invert`, `madctl`, and `width=240`,
`height=320`, `format=rgba-rows`.

## What it does not model

- Reads: a read transfer is answered with zeros, the panel's ID included.
- The reset pin: on the ES3C28P it is wired to the chip's CHIP_PU, so a chip
  reset resets both.
- Partial mode, idle mode, scrolling, gamma, power and interface control.
- The BGR bit is kept in `madctl` but does not swap colours: the panel is
  correct with the init value `0x08`.

The `redraw` input marks the whole panel changed, so the next `render`
returns all rows. A viewer sends `part display input redraw` after it
connects or reconnects.

The `image-start`, `image:<base64>` and `image-end` inputs show a picture
in the panel's memory. It is a whole 240 x 320 frame as RGB565, two bytes
per pixel, high byte first, rows top to bottom. Split the bytes into chunks
and send each chunk as base64 on an `image:` input between `image-start` and
`image-end`. Bad base64, too much data or another size drops the picture,
and the panel keeps what it showed. The next `render` returns all 320 rows. This changes the frame
buffer only; the chip's firmware is not told. Other inputs do nothing.

## Wire it

```json
"display": { "module": "ili9341.wasm",
             "pins": { "CS": 10, "SCK": 12, "MOSI": 11, "MISO": 13, "DC": 46, "BL": 45 } }
```

`MISO` is checked against the bus and may be left out. `BL` may be left out
for a panel that is always lit.

## Build it

```sh
rustup target add wasm32-unknown-unknown
cargo build --release --target wasm32-unknown-unknown
```

The part is `target/wasm32-unknown-unknown/release/ili9341.wasm`. `cargo test`
runs its tests without the emulator.
