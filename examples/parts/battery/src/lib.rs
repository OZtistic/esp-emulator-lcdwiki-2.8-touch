//! A 1S Li-ion battery behind the ES3C28P's voltage divider, written as a
//! virtual part.
//!
//! The LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P) senses its battery on
//! GPIO9 (ADC1 channel 8) through two 200K resistors: the pad carries half the
//! battery voltage. The part claims its ADC pad and holds the loaded terminal
//! voltage there. On battery power, a load current drops the terminal voltage
//! below the open-circuit voltage by load current times the cell internal
//! resistance. On USB power, USB carries the load and the cell has no load
//! drop. The firmware reads the pad with the stock `adc_oneshot` driver and
//! multiplies by two. README.md lists what it leaves out.

use esp_part::prelude::*;

/// The part's own name for its output pin. The board wires it to GPIO9.
const VOUT: &str = "V";

/// Cell voltage limits and start value, in millivolts.
const MIN_MV: u32 = 3000;
const MAX_MV: u32 = 4200;
const DEFAULT_MV: u32 = 3700;
/// Load current limit, in milliamps.
const MAX_LOAD_MA: u32 = 400;
/// Internal resistance start value and limit, in milliohms.
const DEFAULT_RESISTANCE_MOHM: u32 = 150;
const MAX_RESISTANCE_MOHM: u32 = 500;
/// The terminal voltage never goes below this, in millivolts.
const MIN_TERMINAL_MV: u32 = 2500;
/// The board's divider: R14 and R15 are both 200K, so the pad sees half.
const DIVIDER: u32 = 2;

struct Battery {
    /// The chip pin the divider output is wired to, `None` if left unwired.
    pin: Option<u32>,
    /// The open-circuit (rest) cell voltage, in millivolts.
    ocv_mv: u32,
    /// The load current, in milliamps.
    load_ma: u32,
    /// The cell internal resistance, in milliohms.
    resistance_mohm: u32,
    /// True when USB supplies the system load, so the cell carries no load.
    usb_power: bool,
    /// The pad voltage last sent to the emulator.
    reported: Option<u32>,
}

impl Default for Battery {
    fn default() -> Self {
        Self {
            pin: None,
            ocv_mv: DEFAULT_MV,
            load_ma: 0,
            resistance_mohm: DEFAULT_RESISTANCE_MOHM,
            usb_power: false,
            reported: None,
        }
    }
}

impl Battery {
    /// The load current the cell carries: none while USB powers the system.
    fn battery_load_ma(&self) -> u32 {
        if self.usb_power { 0 } else { self.load_ma }
    }

    /// The voltage lost in the cell, in millivolts (mA times mOhm / 1000).
    fn drop_mv(&self) -> u32 {
        ((self.battery_load_ma() as u64 * self.resistance_mohm as u64) / 1000) as u32
    }

    /// The terminal voltage under load, in millivolts.
    fn battery_mv(&self) -> u32 {
        self.ocv_mv.saturating_sub(self.drop_mv()).max(MIN_TERMINAL_MV)
    }

    /// What the divider puts on the ADC pad, in millivolts.
    fn adc_mv(&self) -> u32 {
        (self.battery_mv() + DIVIDER / 2) / DIVIDER
    }
}

impl Device for Battery {
    const NAME: &'static str = "battery";

    /// Where the board wired the divider output. The cell starts at 3.7 V.
    fn configure(&mut self, config: &PartConfig) {
        self.pin = config.pins.get(VOUT).copied();
        self.ocv_mv = DEFAULT_MV;
        self.load_ma = 0;
        self.resistance_mohm = DEFAULT_RESISTANCE_MOHM;
        self.usb_power = false;
    }

    /// The ADC pad the divider output is on.
    fn claims(&self) -> Vec<Claim> {
        self.pin.map(analog).into_iter().collect()
    }

    /// Hold the divided terminal voltage on the pad when it changes.
    fn poll(&mut self, now_ns: u64) -> Option<EmulatorMessage> {
        let pin = self.pin?;
        let mv = self.adc_mv();
        if self.reported == Some(mv) {
            return None;
        }
        self.reported = Some(mv);
        Some(hold(pin, mv, now_ns))
    }

    /// `set:voltage=<volts>` sets the open-circuit cell voltage, from 3.0 to
    /// 4.2 V. `set:load-ma=<mA>` sets the system load current, 0 to 400 mA.
    /// `set:resistance-mohm=<mOhm>` sets the internal resistance, 0 to
    /// 500 mOhm. `set:usb-power=<0|1>` selects Battery (0, default) or USB
    /// power (1). USB power supplies the load, so the cell drop is zero.
    fn on_input(&mut self, name: &str) {
        if let Some(("voltage", value)) = set_value(name) {
            self.ocv_mv = (value * 1000.0).round().clamp(MIN_MV as f64, MAX_MV as f64) as u32;
        } else if let Some(("load-ma", value)) = set_value(name) {
            self.load_ma = value.round().clamp(0.0, MAX_LOAD_MA as f64) as u32;
        } else if let Some(("resistance-mohm", value)) = set_value(name) {
            self.resistance_mohm = value.round().clamp(0.0, MAX_RESISTANCE_MOHM as f64) as u32;
        } else if let Some(("usb-power", value)) = set_value(name) {
            self.usb_power = value != 0.0;
        }
    }

    fn state(&self) -> Option<State> {
        Some(
            State::new()
                .set("battery_mv", self.battery_mv())
                .set("adc_mv", self.adc_mv())
                .set("ocv_mv", self.ocv_mv)
                .set("load_ma", self.battery_load_ma())
                .set("drop_mv", self.drop_mv())
                .set("usb_power", self.usb_power)
                .set("resistance_mohm", self.resistance_mohm),
        )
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
        let s = b.state().unwrap();
        assert_eq!(s.get("load_ma"), Some("0"));
        assert_eq!(s.get("drop_mv"), Some("0"));
        assert_eq!(s.get("ocv_mv"), Some("3700"));
        assert_eq!(s.get("resistance_mohm"), Some("150"));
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
    fn wifi_tx_load_drops_the_terminal_voltage_and_the_pad() {
        let mut b = battery();
        held(&mut b);
        b.on_input("set:load-ma=355");
        b.on_input("set:resistance-mohm=150");
        let s = b.state().unwrap();
        assert_eq!(s.get("ocv_mv"), Some("3700"));
        assert_eq!(s.get("drop_mv"), Some("53"));
        assert_eq!(s.get("battery_mv"), Some("3647"));
        assert_eq!(s.get("adc_mv"), Some("1824"));
        assert_eq!(held(&mut b), Some((9, 1824)));

        // Removing the load brings the terminal voltage back to rest.
        b.on_input("set:load-ma=0");
        assert_eq!(held(&mut b), Some((9, 1850)));
        assert_eq!(b.state().unwrap().get("battery_mv"), Some("3700"));
    }

    #[test]
    fn usb_power_supplies_the_load_without_a_cell_drop() {
        let mut b = battery();
        held(&mut b);
        b.on_input("set:load-ma=355");
        b.on_input("set:resistance-mohm=150");
        assert_eq!(b.state().unwrap().get("battery_mv"), Some("3647"));
        assert_eq!(held(&mut b), Some((9, 1824)));

        // USB power carries the system load, so the cell stays at rest.
        b.on_input("set:usb-power=1");
        let s = b.state().unwrap();
        assert_eq!(s.get("usb_power"), Some("true"));
        assert_eq!(s.get("load_ma"), Some("0"));
        assert_eq!(s.get("drop_mv"), Some("0"));
        assert_eq!(s.get("battery_mv"), Some("3700"));
        assert_eq!(s.get("adc_mv"), Some("1850"));
        assert_eq!(held(&mut b), Some((9, 1850)));

        // The load setting stays. Battery power makes the cell carry it again.
        b.on_input("set:usb-power=0");
        let s = b.state().unwrap();
        assert_eq!(s.get("usb_power"), Some("false"));
        assert_eq!(s.get("load_ma"), Some("355"));
        assert_eq!(s.get("drop_mv"), Some("53"));
        assert_eq!(s.get("battery_mv"), Some("3647"));
        assert_eq!(s.get("adc_mv"), Some("1824"));
        assert_eq!(held(&mut b), Some((9, 1824)));
    }

    #[test]
    fn load_and_resistance_are_clamped() {
        let mut b = battery();
        b.on_input("set:load-ma=9999");
        b.on_input("set:resistance-mohm=9999");
        let s = b.state().unwrap();
        assert_eq!(s.get("load_ma"), Some("400"));
        assert_eq!(s.get("resistance_mohm"), Some("500"));
        assert_eq!(s.get("battery_mv"), Some("3500"), "400 mA * 500 mOhm = 200 mV");
        b.on_input("set:load-ma=-5");
        b.on_input("set:resistance-mohm=-1");
        let s = b.state().unwrap();
        assert_eq!(s.get("load_ma"), Some("0"));
        assert_eq!(s.get("battery_mv"), Some("3700"));
    }

    #[test]
    fn other_inputs_change_nothing() {
        let mut b = battery();
        held(&mut b);
        b.on_input("charge");
        b.on_input("set:voltage=abc");
        b.on_input("set:current=1");
        b.on_input("set:usb-power=abc");
        assert_eq!(held(&mut b), None);
        let s = b.state().unwrap();
        assert_eq!(s.get("battery_mv"), Some("3700"));
        assert_eq!(s.get("usb_power"), Some("false"));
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
