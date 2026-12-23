# Battery: a 1S Li-ion cell behind a voltage divider

A virtual battery, written in Rust. The firmware reads its divided voltage
with the stock `adc_oneshot` driver, as it would read the real cell on the
LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P).

## What it models

A 1S Li-ion cell from 3.0 V to 4.2 V behind the ES3C28P's sense divider: R14
and R15 are both 200K, so GPIO9 (ADC1 channel 8) sees half the battery
voltage. The part claims its ADC pad (`analog(pin)`) and, from `poll`, holds
the divided voltage there (`hold(pin, mv, now)`) whenever the cell voltage
changes. The firmware reads the pad and multiplies by 2.

## What it does not model

- Charge or discharge over time: the voltage changes only when you set it.
- The load the ADC puts on the divider, noise, and the cell's internal
  resistance.
- The charger (TP4054) and the battery protection circuit.

## Interactions

| Name | What it does |
|---|---|
| `set:voltage=<volts>` | Set the cell voltage, 3.0 to 4.2 V. Values outside the range are clamped. |

It starts at 3.7 V, which puts 1850 mV on the pad.

`state` shows `battery_mv` and `adc_mv`.

## Wire it

```json
"battery": { "module": "battery.wasm", "pins": { "V": 9 } }
```

GPIO9 is ADC1 channel 8 on the ESP32-S3. A pad with no ADC channel is
refused when the board loads.

## Build it

```sh
rustup target add wasm32-unknown-unknown
cargo build --release --target wasm32-unknown-unknown
```

The part is `target/wasm32-unknown-unknown/release/battery.wasm`. `cargo test`
runs its tests without the emulator.
