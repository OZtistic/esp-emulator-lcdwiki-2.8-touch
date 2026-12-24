# Battery: a 1S Li-ion cell behind a voltage divider

A virtual battery, written in Rust. The firmware reads its divided voltage
with the stock `adc_oneshot` driver, as it would read the real cell on the
LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P).

## What it models

A 1S Li-ion cell from 3.0 V to 4.2 V behind the ES3C28P's sense divider: R14
and R15 are both 200K, so GPIO9 (ADC1 channel 8) sees half the terminal
voltage. The part claims its ADC pad (`analog(pin)`) and, from `poll`, holds
the divided terminal voltage there (`hold(pin, mv, now)`) whenever it
changes. The firmware reads the pad and multiplies by 2.

The cell has an internal resistance and a load current. The terminal voltage
is the open-circuit voltage minus `load current × internal resistance`
(voltage drop = `load_ma × resistance_mohm / 1000` mV), clamped at 2.5 V.
The default internal resistance is 150 mΩ, so a 355 mA Wi-Fi transmit load
drops the terminal voltage by 53 mV. The ADC pad carries half the terminal
voltage, so the firmware reads the drop too.

## What it does not model

- Charge or discharge over time: the open-circuit voltage changes only when
  you set it.
- Automatic load bursts. The load current changes only when you set it.
- The load the ADC puts on the divider, noise, and cell chemistry beyond
  the internal resistance above.
- The charger (TP4054) and the battery protection circuit.

## Interactions

| Name | What it does |
|---|---|
| `set:voltage=<volts>` | Set the open-circuit (rest) cell voltage, 3.0 to 4.2 V. Values outside the range are clamped. |
| `set:load-ma=<mA>` | Set the load current, 0 to 400 mA. Values outside the range are clamped. |
| `set:resistance-mohm=<mOhm>` | Set the internal resistance, 0 to 500 mΩ (default 150). Values outside the range are clamped. |

It starts at 3.7 V with 0 mA load and 150 mΩ internal resistance, which puts
1850 mV on the pad.

`state` shows `battery_mv` (terminal voltage under load), `adc_mv`,
`ocv_mv` (open-circuit voltage), `load_ma`, and `drop_mv`.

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
