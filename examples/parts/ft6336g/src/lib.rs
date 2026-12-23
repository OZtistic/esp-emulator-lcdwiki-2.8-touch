//! An FT6336G capacitive touch controller on I2C, written as a virtual part
//! somebody touches.
//!
//! The firmware reads it as FocalTech's FT6x36 family is read: write one byte
//! to set the register pointer, then read from it (the pointer advances on
//! its own). The touch report starts at 0x02 (`TD_STATUS`, the number of
//! points) followed by six bytes per point from 0x03 (`P1_XH`..`P1_MISC`).
//! The controller pulls its active-low INT pin for each new report, and the
//! firmware reset pin holds the controller in reset while low. A page or a
//! script puts a finger down, moves it and lifts it with `on_input`.
//! README.md lists what it leaves out.

use esp_part::prelude::*;

const SCL: &str = "SCL";
const SDA: &str = "SDA";
/// The interrupt output, active low. Left out on a board that polls.
const INT: &str = "INT";
/// The active-low reset input, driven by the firmware. Left out if not wired.
const RST: &str = "RST";

const DEFAULT_ADDR: u32 = 0x38;

/// The panel the controller is bonded to.
const WIDTH: u16 = 240;
const HEIGHT: u16 = 320;

/// The registers the driver reads.
const DEVICE_MODE: u8 = 0x00;
const TD_STATUS: u8 = 0x02;
const P1_XH: u8 = 0x03;
const P2_MISC: u8 = 0x0E;
const TH_GROUP: u8 = 0x80;
const ID_G_CIPHER_MID: u8 = 0x9F;
const ID_G_CIPHER_LOW: u8 = 0xA0;
const ID_G_LIB_VERSION_H: u8 = 0xA1;
const ID_G_LIB_VERSION_L: u8 = 0xA2;
const ID_G_CIPHER_HIGH: u8 = 0xA3;
const ID_G_MODE: u8 = 0xA4;
const ID_G_FIRMID: u8 = 0xA6;
const ID_G_FOCALTECH_ID: u8 = 0xA8;
const ID_G_RELEASE_CODE_ID: u8 = 0xAF;
const ID_G_STATE: u8 = 0xBC;

/// The values of the read-only identification registers of an FT6336G.
const CIPHER_MID: u8 = 0x26;
const CIPHER_LOW_FT6336G: u8 = 0x01;
const LIB_VER_H: u8 = 0x10;
const LIB_VER_L: u8 = 0x01;
const CIPHER_HIGH: u8 = 0x64;
const FOCALTECH_ID: u8 = 0x11;
const RELEASE_CODE_ID: u8 = 0x01;

/// The event flag in `P1_XH` bits 7:6.
const EVENT_PUT_DOWN: u8 = 0x00;
const EVENT_CONTACT: u8 = 0x02;

/// INT is low for this long for a report, and a finger held down is reported
/// again this often.
const INT_LOW_NS: u32 = 2_000_000;
const REPORT_NS: u64 = 16_000_000;
/// How long a `tap` holds the finger down.
const TAP_NS: u64 = 120_000_000;
/// The shortest press: a finger lifted sooner stays down this long, so the
/// firmware reads the press before the release.
const MIN_PRESS_NS: u64 = 50_000_000;

struct Ft6336g {
    scl: Option<u32>,
    sda: Option<u32>,
    int: Option<u32>,
    rst: Option<u32>,
    addr: u32,
    /// The register file behind the auto-incrementing pointer: thresholds,
    /// rate settings and the writable mode registers.
    regs: [u8; 256],
    ptr: u8,
    /// Where the finger is, while one is down.
    point: Option<(u16, u16)>,
    /// The event flag of the current report: put down, or contact.
    event: u8,
    /// The controller is held in reset by the RST pin.
    in_reset: bool,
    /// A report is new: INT is owed a pulse.
    notify: bool,
    /// When INT was last pulsed.
    last_int: u64,
    /// When the finger went down: the time of the first `poll` after it.
    down_at: Option<u64>,
    /// The finger lifts once it has been down this long: a tap, or a finger
    /// lifted that `poll` has not let go yet.
    hold: Option<u64>,
}

impl Default for Ft6336g {
    fn default() -> Self {
        let mut regs = [0u8; 256];
        regs[ID_G_MODE as usize] = 0x01; // interrupt trigger mode
        regs[ID_G_RELEASE_CODE_ID as usize] = RELEASE_CODE_ID;
        regs[ID_G_STATE as usize] = 0x01;
        Self {
            scl: None,
            sda: None,
            int: None,
            rst: None,
            addr: DEFAULT_ADDR,
            regs,
            ptr: 0,
            point: None,
            event: EVENT_PUT_DOWN,
            in_reset: false,
            notify: false,
            last_int: 0,
            down_at: None,
            hold: None,
        }
    }
}

impl Device for Ft6336g {
    const NAME: &'static str = "ft6336g";
    const ON_BUS: bool = true;

    fn configure(&mut self, config: &PartConfig) {
        self.scl = config.pins.get(SCL).copied();
        self.sda = config.pins.get(SDA).copied();
        self.int = config.pins.get(INT).copied();
        self.rst = config.pins.get(RST).copied();
        self.addr = if config.addr == 0 { DEFAULT_ADDR } else { config.addr };
    }

    fn claims(&self) -> Vec<Claim> {
        let i2c = I2cClaim { addr: self.addr, scl_pin: self.scl, sda_pin: self.sda };
        let mut claims = vec![Claim { what: Some(claim::What::I2c(i2c)) }];
        claims.extend(self.int.and_then(drives_pin));
        claims.extend(self.rst.and_then(watches_pin));
        claims
    }

    /// The reset pin: low holds the controller in reset.
    fn on_pins(&mut self, levels: u64, _now_ns: u64) {
        if let Some(rst) = self.rst {
            let high = levels.checked_shr(rst).is_some_and(|bits| bits & 1 == 1);
            if !high && !self.in_reset {
                self.in_reset = true;
                self.ptr = 0;
                self.point = None;
                self.notify = false;
                self.down_at = None;
                self.hold = None;
            } else if high && self.in_reset {
                self.in_reset = false;
                self.ptr = 0;
            }
        }
    }

    fn on_bus(&mut self, request: &BusRequest) -> Option<BusReply> {
        let (correlation_id, op) = (request.correlation_id, BusOp::I2c as i32);
        let mut reply = BusReply { correlation_id, op, ..Default::default() };
        let Some(bus_request::Op::I2c(i2c)) = &request.op else { return Some(reply) };
        if i2c.addr != self.addr {
            return Some(reply);
        }
        if let Some((&reg, rest)) = i2c.write.split_first() {
            self.ptr = reg;
            if !self.in_reset {
                for &b in rest {
                    self.write_reg(self.ptr, b);
                    self.ptr = self.ptr.wrapping_add(1);
                }
            }
        }
        reply.ack = true;
        reply.data = (0..i2c.read_len as usize).map(|i| self.read_reg(self.ptr.wrapping_add(i as u8))).collect();
        if i2c.read_len > 0 {
            self.ptr = self.ptr.wrapping_add(i2c.read_len as u8);
        }
        Some(reply)
    }

    /// Lifts a finger whose time is up. INT: a pulse for each new report, and
    /// again while a finger stays down. A level held low would storm a
    /// driver that takes it as one.
    fn poll(&mut self, now_ns: u64) -> Option<EmulatorMessage> {
        // A chip reset starts emulated time over.
        if self.last_int > now_ns {
            self.last_int = 0;
        }
        if self.in_reset {
            return None;
        }
        if self.point.is_some() {
            // A chip reset starts time over, and the press with it.
            let down = self.down_at.filter(|&at| at <= now_ns).unwrap_or(now_ns);
            self.down_at = Some(down);
            if self.hold.is_some_and(|hold| now_ns >= down + hold) {
                self.lift();
            }
        }
        let held = self.point.is_some() && now_ns >= self.last_int + REPORT_NS;
        let notify = std::mem::take(&mut self.notify);
        if !notify && !held {
            return None;
        }
        self.last_int = now_ns;
        // A repeated report while the finger stays is a contact, not a new
        // put-down.
        if !notify && self.point.is_some() {
            self.event = EVENT_CONTACT;
        }
        Some(play(self.int?, false, &[INT_LOW_NS], now_ns))
    }

    /// `down:X,Y` puts a finger on the panel, `move:X,Y` moves it, `up`
    /// lifts it, and `tap:X,Y` is a finger down and up again.
    fn on_input(&mut self, name: &str) {
        if self.in_reset {
            return;
        }
        let (kind, at) = name.split_once(':').unwrap_or((name, ""));
        let point = at.split_once(',').and_then(|(x, y)| {
            let (x, y) = (x.trim().parse::<u16>().ok()?, y.trim().parse::<u16>().ok()?);
            Some((x.min(WIDTH - 1), y.min(HEIGHT - 1)))
        });
        match (kind, point) {
            ("down" | "tap", Some(p)) => {
                self.point = Some(p);
                self.event = EVENT_PUT_DOWN;
                self.down_at = None;
                self.hold = (kind == "tap").then_some(TAP_NS);
                self.notify = true;
            }
            // A move with no finger down is not a touch.
            ("move", Some(p)) if self.point.is_some() && self.point != Some(p) => {
                self.point = Some(p);
                self.event = EVENT_CONTACT;
                self.notify = true;
            }
            // `poll` lets go, no sooner than the shortest press.
            ("up", _) if self.point.is_some() => self.hold = Some(MIN_PRESS_NS),
            _ => {}
        }
    }

    fn state(&self) -> Option<State> {
        let state = State::new().set("touched", self.point.is_some()).set("in_reset", self.in_reset);
        Some(match self.point {
            Some((x, y)) => state.set("x", x).set("y", y),
            None => state,
        })
    }
}

impl Ft6336g {
    fn lift(&mut self) {
        self.point = None;
        self.hold = None;
        self.notify = true;
    }

    fn write_reg(&mut self, addr: u8, value: u8) {
        // Only the writable configuration and mode registers keep a value.
        if matches!(addr, TH_GROUP..=0xBC) && !matches!(addr, 0xA0..=0xA3 | 0xA6 | 0xA8 | 0xAF) {
            self.regs[addr as usize] = value;
        }
    }

    fn read_reg(&self, addr: u8) -> u8 {
        if self.in_reset {
            return 0;
        }
        match addr {
            DEVICE_MODE => 0x00,
            0x01 => 0x00, // no gesture
            TD_STATUS => u8::from(self.point.is_some()),
            P1_XH..=P2_MISC => match self.point {
                Some((x, y)) if addr <= 0x08 => match addr {
                    0x03 => (self.event << 6) | ((x >> 8) as u8 & 0x0F),
                    0x04 => (x & 0xFF) as u8,
                    0x05 => (y >> 8) as u8 & 0x0F,
                    0x06 => (y & 0xFF) as u8,
                    0x07 => 0x20, // weight
                    _ => 0x00,    // area
                },
                _ => 0x00,
            },
            ID_G_CIPHER_MID => CIPHER_MID,
            ID_G_CIPHER_LOW => CIPHER_LOW_FT6336G,
            ID_G_LIB_VERSION_H => LIB_VER_H,
            ID_G_LIB_VERSION_L => LIB_VER_L,
            ID_G_CIPHER_HIGH => CIPHER_HIGH,
            ID_G_FIRMID => 0x00,
            ID_G_FOCALTECH_ID => FOCALTECH_ID,
            ID_G_RELEASE_CODE_ID => RELEASE_CODE_ID,
            _ => self.regs[addr as usize],
        }
    }
}

// The longest transfer is a report read of a few tens of bytes.
esp_part::export_part!(Ft6336g, buffer = 512);

#[cfg(test)]
mod tests {
    use super::*;

    fn touch() -> Ft6336g {
        let mut t = Ft6336g::default();
        let pins = [(SCL, 15), (SDA, 16), (INT, 17), (RST, 18)].iter().map(|(n, p)| (n.to_string(), *p)).collect();
        t.configure(&PartConfig { pins, ..Default::default() });
        t.on_pins(1 << 18, 0);
        t
    }

    fn xfer(t: &mut Ft6336g, write: &[u8], read_len: u32) -> Vec<u8> {
        let i2c = I2cTransaction { addr: DEFAULT_ADDR, write: write.to_vec(), read_len, ..Default::default() };
        let reply = t.on_bus(&BusRequest { op: Some(bus_request::Op::I2c(i2c)), ..Default::default() }).unwrap();
        assert!(reply.ack);
        reply.data
    }

    /// TD_STATUS and the first point's six bytes, as esp_lcd_touch_ft5x06
    /// reads them.
    fn report(t: &mut Ft6336g) -> Vec<u8> {
        let mut data = xfer(t, &[TD_STATUS], 1);
        data.extend(xfer(t, &[P1_XH], 6));
        data
    }

    #[test]
    fn it_claims_its_address_drives_int_and_watches_reset() {
        let t = touch();
        let claims = t.claims();
        assert!(matches!(&claims[0].what, Some(claim::What::I2c(c)) if c.addr == 0x38 && c.scl_pin == Some(15) && c.sda_pin == Some(16)));
        assert_eq!(claims[1], drives(1 << 17));
        assert_eq!(claims[2], watches(1 << 18));
    }

    #[test]
    fn the_driver_finds_an_ft6336g() {
        let mut t = touch();
        assert_eq!(xfer(&mut t, &[0x9F], 1), [0x26]);
        assert_eq!(xfer(&mut t, &[0xA0], 1), [0x01]);
        assert_eq!(xfer(&mut t, &[0xA3], 1), [0x64]);
        assert_eq!(xfer(&mut t, &[0xA8], 1), [0x11]);
        assert_eq!(xfer(&mut t, &[0xAF], 1), [0x01]);
        assert_eq!(xfer(&mut t, &[0xA4], 1), [0x01]);
        assert_eq!(xfer(&mut t, &[0xA1], 3), [0x10, 0x01, 0x64], "auto-increment across the id block");
        assert_eq!(xfer(&mut t, &[0xA4], 5)[4], 0x11, "vendor id at 0xA8");
    }

    #[test]
    fn written_configuration_reads_back() {
        let mut t = touch();
        xfer(&mut t, &[0x88, 0x50], 0);
        assert_eq!(xfer(&mut t, &[0x88], 1), [0x50]);
    }

    #[test]
    fn a_finger_is_reported_with_a_pulse_and_again_while_it_stays() {
        let mut t = touch();
        assert!(t.poll(1_000).is_none() && report(&mut t)[0] == 0, "untouched: no pulse, no report");
        t.on_input("down:120,160");
        let pulse = t.poll(2_000).expect("INT for the new report");
        assert_eq!(pulse, play(17, false, &[INT_LOW_NS], 2_000));
        assert!(t.poll(3_000).is_none(), "one pulse a report");
        // TD_STATUS=1, P1_XH = put down, x = 0x078, P1_YH = id 0, y = 0x0A0.
        assert_eq!(report(&mut t), [1, 0x00, 0x78, 0x00, 0xA0, 0x20, 0x00]);
        assert!(t.poll(2_000 + REPORT_NS).is_some(), "held: reported again");
        assert_eq!(report(&mut t)[1] >> 6, EVENT_CONTACT, "a repeat is a contact");
    }

    #[test]
    fn a_lifted_finger_is_reported_as_no_points() {
        let mut t = touch();
        t.on_input("down:1,2");
        t.poll(0);
        t.on_input("up");
        assert!(t.poll(MIN_PRESS_NS).is_some());
        assert_eq!(report(&mut t), [0; 7], "no point down");
        assert!(t.poll(MIN_PRESS_NS + 10 * REPORT_NS).is_none());
    }

    #[test]
    fn a_tap_lifts_by_itself_and_a_move_needs_a_finger() {
        let mut t = touch();
        t.on_input("move:5,5");
        assert!(t.poll(0).is_none() && t.point.is_none());
        t.on_input("tap:239,900");
        assert!(t.poll(1_000).is_some());
        assert_eq!(t.point, Some((239, 319)), "kept on the panel");
        t.poll(1_000 + TAP_NS - 1);
        assert!(t.point.is_some());
        assert!(t.poll(1_000 + TAP_NS).is_some() && t.point.is_none(), "lifted, with its report");
    }

    #[test]
    fn a_finger_lifted_at_once_is_still_a_press() {
        let mut t = touch();
        t.poll(1_000);
        // Down and up with no time between them, as from a page that fell behind.
        t.on_input("down:10,20");
        t.on_input("up");
        assert!(t.poll(2_000).is_some() && t.point.is_some(), "the press is reported first");
        assert_eq!(report(&mut t)[0], 1);
        t.poll(2_000 + MIN_PRESS_NS - 1);
        assert!(t.point.is_some(), "down for the shortest press");
        assert!(t.poll(2_000 + MIN_PRESS_NS).is_some() && t.point.is_none(), "then it lifts");
        // A press longer than that lifts when the finger does.
        t.on_input("down:10,20");
        t.poll(1_000_000_000);
        t.poll(1_100_000_000);
        t.on_input("up");
        assert!(t.poll(1_100_000_001).is_some() && t.point.is_none());
    }

    #[test]
    fn the_reset_pin_holds_the_controller_in_reset() {
        let mut t = touch();
        t.on_input("down:50,60");
        t.poll(1_000);
        t.on_pins(0, 2_000);
        assert!(t.state().unwrap().get("in_reset") == Some("true"));
        assert_eq!(report(&mut t), [0; 7], "held in reset: no points");
        assert!(t.poll(3_000).is_none(), "no interrupt in reset");
        t.on_input("tap:50,60");
        assert!(t.point.is_none(), "ignored in reset");
        t.on_pins(1 << 18, 4_000);
        assert!(t.state().unwrap().get("in_reset") == Some("false"));
        t.on_input("down:50,60");
        assert!(t.poll(5_000).is_some() && report(&mut t)[0] == 1, "awake again");
    }

    #[test]
    fn a_chip_reset_starts_the_press_over() {
        let mut t = touch();
        t.on_input("down:10,20");
        t.poll(5_000_000_000);
        // Emulated time starts over at a chip reset.
        t.poll(1_000);
        t.on_input("up");
        t.poll(1_000 + MIN_PRESS_NS - 1);
        assert!(t.point.is_some());
        t.poll(1_000 + MIN_PRESS_NS);
        assert!(t.point.is_none());
    }

    #[test]
    fn its_int_on_a_net_claims_no_pad() {
        let mut t = Ft6336g::default();
        let pins = [(SCL, 15), (SDA, 16), (INT, 64)].iter().map(|(n, p)| (n.to_string(), *p)).collect();
        t.configure(&PartConfig { pins, ..Default::default() });
        assert!(t.claims().iter().all(|c| !matches!(c.what, Some(claim::What::Gpio(_)))));
    }
}
