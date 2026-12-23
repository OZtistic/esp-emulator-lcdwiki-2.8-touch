# FT6336G: an example part that somebody touches

A virtual FT6336G capacitive touch controller on I2C, written in Rust. It is
the touch panel of the LCDWIKI 2.8inch IPS ESP32-S3 display module (ES3C28P).
Firmware reads it as FocalTech's FT6x36 family is read, and a page or a
script puts a finger down, moves it and lifts it.

## What it models

A register file behind an auto-incrementing pointer: a write sets the pointer
from its first byte and writes the rest into the registers after it, and a
read returns bytes from the pointer on. Firmware reads the touch report from
`TD_STATUS` (0x02) and the point records from `P1_XH` (0x03), as
`esp_lcd_touch_ft5x06` does.

| Registers | What they hold |
|---|---|
| `00h` | Device mode (working). |
| `02h` | `TD_STATUS`: 1 while a finger is down, 0 otherwise. |
| `03h`..`08h` | Point 1: event flag and 12-bit X and Y, weight, area. The event is put down (`00b`) for a new touch and contact (`10b`) for later reports. |
| `09h`..`0Eh` | Point 2: zeros (one finger is modelled). |
| `80h`..`BC` | Thresholds, rate and mode registers that the driver writes: kept and read back. |
| `9Fh`, `A0h`, `A1h`, `A2h`, `A3h` | Chip and library identification: `26 01 10 01 64` (FT6336G). |
| `A8h`, `AFh` | FocalTech vendor ID `11h`, release code `01h`. |

With the `INT` pin wired, the part pulls it low for 2 ms for each new report
and again while a finger stays down. The firmware reset pin (`RST`) is
watched: low holds the controller in reset, and its registers read zero.

## What you can do with it

`on_input` takes `down:X,Y`, `move:X,Y`, `up` and `tap:X,Y`. Coordinates are
clamped to the 240 x 320 panel. `state` shows `touched`, `x`, `y` while
touched, and `in_reset`.

## What it does not model

- A second finger, gestures, and real weight and area values.
- Power modes and the interrupt mode register: `A4h` is stored, but INT is
  always pulsed.
- The controller's own coordinate mapping onto the glass.

## Wire it

```json
"touch": { "module": "ft6336g.wasm",
           "pins": { "SCL": 15, "SDA": 16, "INT": 17, "RST": 18 } }
```

`INT` may be left out for a firmware that polls, and `RST` for a board that
does not wire it.

## Build it

```sh
rustup target add wasm32-unknown-unknown
cargo build --release --target wasm32-unknown-unknown
```

The part is `target/wasm32-unknown-unknown/release/ft6336g.wasm`. `cargo test`
runs its tests without the emulator.
