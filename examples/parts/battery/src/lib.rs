//! A 1S Li-ion battery behind the ES3C28P's voltage divider, written as a
//! virtual part.
//!
//! The LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P) senses its battery on
//! GPIO9 (ADC1 channel 8) through two 200K resistors: the pad carries half the
//! battery voltage. The part claims its ADC pad and holds that divided voltage
//! there, and the firmware reads it with the stock `adc_oneshot` driver and
//! multiplies by two. README.md lists what it leaves out.

use esp_part::prelude::*;

/// The part's own name for its output pin. The board wires it to GPIO9.
const VOUT: &str = "V";

/// A 1S Li-ion cell, in millivolts. The part starts at its nominal voltage.
const MIN_MV: u32 = 3000;
const MAX_MV: u32 = 4200;
const DEFAULT_MV: u32 = 3700;
/// The board's divider: R14 and R15 are both 200K, so the pad sees half.
const DIVIDER: u32 = 2;

struct Battery {
    /// The chip pin the divider output is wired to, `None` if left unwired.
    pin: Option<u32>,
    /// The battery voltage, in millivolts.
    battery_mv: u32,
    /// The pad voltage last sent to the emulator.
    reported: Option<u32>,
}

impl Default for Battery {
    fn default() -> Self {
        Self {
            pin: None,
            battery_mv: DEFAULT_MV,
            reported: None,
        }
    }
}

impl Battery {
    /// What the divider puts on the ADC pad, in millivolts.
    fn adc_mv(&self) -> u32 {
        (self.battery_mv + DIVIDER / 2) / DIVIDER
    }
}

impl Device for Battery {
    const NAME: &'static str = "battery";

    /// Where the board wired the divider output. The cell starts at 3.7 V.
    fn configure(&mut self, config: &PartConfig) {
        self.pin = config.pins.get(VOUT).copied();
        self.battery_mv = DEFAULT_MV;
    }

    /// The ADC pad the divider output is on.
    fn claims(&self) -> Vec<Claim> {
        self.pin.map(analog).into_iter().collect()
    }

    /// Hold the divided voltage on the pad whenever the cell voltage changes.
    fn poll(&mut self, now_ns: u64) -> Option<EmulatorMessage> {
        let pin = self.pin?;
        let mv = self.adc_mv();
        if self.reported == Some(mv) {
            return None;
        }
        self.reported = Some(mv);
        Some(hold(pin, mv, now_ns))
    }

    /// `set:voltage=<volts>` sets the cell voltage, from 3.0 to 4.2 V.
    fn on_input(&mut self, name: &str) {
        if let Some(("voltage", value)) = set_value(name) {
            self.battery_mv = (value * 1000.0).round().clamp(MIN_MV as f64, MAX_MV as f64) as u32;
        }
    }

    fn state(&self) -> Option<State> {
        Some(State::new().set("battery_mv", self.battery_mv).set("adc_mv", self.adc_mv()))
    }
}

esp_part::export_part!(Battery);

// The device runs on the host too, so `cargo test` checks it without an
// emulator.
#[cfg(test)]
mod tests {
    use super::*;

    /// Wired as the board wires it: the divider output on GPIO9.
    fn battery() -> Battery {
        let mut b = Battery::default();
        b.configure(&PartConfig { pins: [(VOUT.to_string(), 9)].into(), ..Default::default() });
        b
    }

    /// The pad and millivolts of what `poll` sends, if anything.
    fn held(b: &mut Battery) -> Option<(u32, u32)> {
        match b.poll(0)?.payload? {
            esp_part::Payload::AnalogDrive(a) => Some((a.pin, a.millivolts)),
            other => panic!("not an AnalogDrive: {other:?}"),
        }
    }

    #[test]
    fn it_claims_gpio9_and_starts_at_3_7_volts() {
        let mut b = battery();
        assert_eq!(b.claims(), vec![analog(9)]);
        assert_eq!(held(&mut b), Some((9, 1850)));
        assert_eq!(held(&mut b), None, "said once, then held");
    }

    #[test]
    fn setting_the_voltage_moves_the_pad() {
        let mut b = battery();
        held(&mut b);
        b.on_input("set:voltage=4.2");
        assert_eq!(held(&mut b), Some((9, 2100)));
        b.on_input("set:voltage=3.0");
        assert_eq!(held(&mut b), Some((9, 1500)));
        b.on_input("set:voltage=3.75");
        assert_eq!(held(&mut b), Some((9, 1875)));
    }

    #[test]
    fn the_voltage_stays_within_the_cell_range() {
        let mut b = battery();
        b.on_input("set:voltage=4.5");
        assert_eq!(b.state().unwrap().get("battery_mv"), Some("4200"));
        b.on_input("set:voltage=2.0");
        assert_eq!(b.state().unwrap().get("battery_mv"), Some("3000"));
    }

    #[test]
    fn other_inputs_change_nothing() {
        let mut b = battery();
        held(&mut b);
        b.on_input("charge");
        b.on_input("set:voltage=abc");
        b.on_input("set:current=1");
        assert_eq!(held(&mut b), None);
        assert_eq!(b.state().unwrap().get("battery_mv"), Some("3700"));
    }

    #[test]
    fn an_unwired_battery_claims_and_holds_nothing() {
        let mut b = Battery::default();
        b.configure(&PartConfig::default());
        assert!(b.claims().is_empty());
        assert_eq!(held(&mut b), None);
    }

    #[test]
    fn it_shows_the_battery_and_pad_voltage() {
        let s = battery().state().unwrap();
        assert_eq!((s.get("battery_mv"), s.get("adc_mv")), (Some("3700"), Some("1850")));
    }
}
