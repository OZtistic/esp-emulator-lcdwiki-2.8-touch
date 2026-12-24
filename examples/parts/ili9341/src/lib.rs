//! An ILI9341V 240 x 320 IPS panel on 4-wire SPI, written as a virtual part
//! that draws.
//!
//! The firmware drives it as `esp_lcd`'s SPI panel IO does: every transfer on
//! the panel's chip select carries either a command byte (the D/C pin low) or
//! parameter and pixel bytes (D/C high). The command list and the reset timing
//! come from LCDWIKI's `ILI9341V_Init.txt` for the 2.8inch IPS ESP32-S3
//! display (ES3C28P). `part_render` hands out what the panel shows as RGBA
//! rows in its native 240 x 320 portrait orientation. The backlight pin is
//! watched: the panel is dark while it is low. README.md lists what it leaves
//! out.

use esp_part::prelude::*;

/// The part's own pin names. `CS` is what the emulator finds the device by;
/// the others are checked against that bus. `DC` is the data/command pin,
/// read from the transfer's own `pin_levels`, and `BL` is the backlight
/// enable (high = lit). `MISO` is checked against the bus.
const CS: &str = "CS";
const SCK: &str = "SCK";
const MOSI: &str = "MOSI";
const MISO: &str = "MISO";
const DC: &str = "DC";
const BL: &str = "BL";

const WIDTH: usize = 240;
const HEIGHT: usize = 320;
/// What `render` hands out before the rows: the first row, how many rows,
/// and the panel's width and height, each 16 bits, little-endian.
const HEADER: usize = 8;

/// Commands the part acts on. Every other command is accepted and changes
/// nothing.
const SWRESET: u8 = 0x01;
const SLPIN: u8 = 0x10;
const SLPOUT: u8 = 0x11;
const INVOFF: u8 = 0x20;
const INVON: u8 = 0x21;
const DISPOFF: u8 = 0x28;
const DISPON: u8 = 0x29;
const CASET: u8 = 0x2A;
const RASET: u8 = 0x2B;
const RAMWR: u8 = 0x2C;
const RAMWRC: u8 = 0x3C;
const MADCTL: u8 = 0x36;
const COLMOD: u8 = 0x3A;

struct Ili9341 {
    cs: Option<u32>,
    sck: Option<u32>,
    mosi: Option<u32>,
    miso: Option<u32>,
    dc: Option<u32>,
    bl: Option<u32>,
    /// The frame buffer: RGBA, rows top to bottom, in the panel's native
    /// 240 x 320 orientation.
    fb: Vec<u8>,
    /// The command under way, and its parameters so far.
    cmd: Option<u8>,
    args: Vec<u8>,
    /// The window (CASET, RASET), first and last, inclusive, in memory
    /// coordinates (after the MADCTL exchange).
    cols: (usize, usize),
    rows: (usize, usize),
    /// Where the next pixel goes.
    x: usize,
    y: usize,
    /// Bytes a pixel: 2 for RGB565, 3 for RGB666 and RGB888.
    bpp: usize,
    /// A pixel's first bytes, when a transfer ended inside it.
    part: Vec<u8>,
    on: bool,
    asleep: bool,
    /// MADCTL: MY (0x80), MX (0x40), MV (0x20), BGR (0x08).
    madctl: u8,
    invert: bool,
    /// The level of the backlight pin.
    backlight: bool,
    /// What the panel showed at the last `render`: lit, or dark.
    shown_lit: bool,
    /// The rows changed since `render` last answered, first and last.
    dirty: Option<(usize, usize)>,
    out: Vec<u8>,
    /// A picture coming in through `image-start`, `image:` and `image-end`:
    /// RGB565, high byte first, rows top to bottom.
    image: Vec<u8>,
    loading_image: bool,
}

impl Default for Ili9341 {
    fn default() -> Self {
        let mut fb = vec![0; WIDTH * HEIGHT * 4];
        fb.chunks_exact_mut(4).for_each(|p| p[3] = 0xFF);
        Self {
            cs: None,
            sck: None,
            mosi: None,
            miso: None,
            dc: None,
            bl: None,
            fb,
            cmd: None,
            args: Vec::new(),
            cols: (0, WIDTH - 1),
            rows: (0, HEIGHT - 1),
            x: 0,
            y: 0,
            bpp: 2,
            part: Vec::new(),
            on: false,
            asleep: true,
            madctl: 0x00,
            invert: false,
            backlight: false,
            shown_lit: false,
            // The first `render` draws the dark panel.
            dirty: Some((0, HEIGHT - 1)),
            out: Vec::new(),
            image: Vec::new(),
            loading_image: false,
        }
    }
}

impl Device for Ili9341 {
    const NAME: &'static str = "ili9341";
    const ON_BUS: bool = true;

    fn configure(&mut self, config: &PartConfig) {
        let pin = |name: &str| config.pins.get(name).copied();
        self.cs = pin(CS);
        self.sck = pin(SCK);
        self.mosi = pin(MOSI);
        self.miso = pin(MISO);
        self.dc = pin(DC);
        self.bl = pin(BL);
    }

    /// The SPI chip select the panel is selected by, with its bus pads for
    /// the emulator to check, and the backlight pin it watches.
    fn claims(&self) -> Vec<Claim> {
        let spi = SpiClaim {
            cs_pin: self.cs,
            clk_pin: self.sck,
            mosi_pin: self.mosi,
            miso_pin: self.miso,
            ..Default::default()
        };
        let mut claims = vec![Claim { what: Some(claim::What::Spi(spi)) }];
        claims.extend(self.bl.and_then(watches_pin));
        claims
    }

    /// The backlight pin, as the chip drives it. High lights the backlight.
    fn on_pins(&mut self, levels: u64, _now_ns: u64) {
        if let Some(bl) = self.bl {
            self.backlight = levels.checked_shr(bl).is_some_and(|bits| bits & 1 == 1);
        }
    }

    /// One SPI transfer on the panel's chip select. D/C low carries commands,
    /// D/C high carries the current command's parameters or pixels. A read is
    /// answered with zeros: the panel's ID is not modelled.
    fn on_bus(&mut self, request: &BusRequest) -> Option<BusReply> {
        let Some(bus_request::Op::Spi(spi)) = &request.op else { return None };
        let data = self.dc.is_some_and(|dc| dc < 64 && (spi.pin_levels >> dc) & 1 == 1);
        for &b in &spi.tx {
            if data {
                self.data(b);
            } else {
                self.command(b);
            }
        }
        if !spi.cs_keep_active {
            // Chip select rises: the command under way is over.
            self.finish();
        }
        (spi.rx_len > 0).then(|| BusReply {
            correlation_id: request.correlation_id,
            ack: true,
            data: vec![0; spi.rx_len as usize],
            op: BusOp::Spi as i32,
        })
    }

    fn state(&self) -> Option<State> {
        Some(
            State::new()
                .set("on", self.lit())
                .set("asleep", self.asleep)
                .set("backlight", self.bl.is_none() || self.backlight)
                .set("invert", self.invert)
                .set("madctl", self.madctl)
                .set("width", WIDTH)
                .set("height", HEIGHT)
                .set("format", "rgba-rows"),
        )
    }

    /// `redraw` marks the whole panel changed, so the next `render` returns
    /// every row. A viewer calls it after it connects or reconnects.
    ///
    /// `image-start`, `image:<base64>` and `image-end` load a whole picture
    /// into the frame buffer: 240 x 320 RGB565, high byte first. Each
    /// `image:` input carries one base64 chunk.
    fn on_input(&mut self, name: &str) {
        if name == "redraw" {
            self.dirty = Some((0, HEIGHT - 1));
        } else if name == "image-start" {
            self.image.clear();
            self.loading_image = true;
        } else if name == "image-end" {
            self.show_image();
        } else if let Some(data) = name.strip_prefix("image:") {
            self.image_chunk(data);
        }
    }

    /// The rows that changed since the last call, after the header: RGBA,
    /// rows top to bottom, in the panel's native portrait orientation. A
    /// panel that is off, asleep or unlit is dark, whatever its memory holds.
    fn render(&mut self) -> Option<&[u8]> {
        let lit = self.lit();
        if lit != self.shown_lit {
            self.shown_lit = lit;
            self.dirty = Some((0, HEIGHT - 1));
        }
        let (first, last) = self.dirty.take()?;
        let count = last - first + 1;
        self.out.clear();
        self.out.reserve(HEADER + count * WIDTH * 4);
        for v in [first, count, WIDTH, HEIGHT] {
            self.out.extend_from_slice(&(v as u16).to_le_bytes());
        }
        let rows = &self.fb[first * WIDTH * 4..(last + 1) * WIDTH * 4];
        if lit {
            self.out.extend_from_slice(rows);
        } else {
            self.out.extend(rows.chunks_exact(4).flat_map(|_| [0, 0, 0, 0xFF]));
        }
        Some(&self.out)
    }
}

impl Ili9341 {
    /// Lit only when the display is on and awake and the backlight is on (or
    /// no backlight pin is wired).
    fn lit(&self) -> bool {
        self.on && !self.asleep && (self.bl.is_none() || self.backlight)
    }

    /// Add one base64 chunk of the picture being loaded. Bad base64 or more
    /// data than a whole frame cancels the load.
    fn image_chunk(&mut self, data: &str) {
        if !self.loading_image {
            return;
        }
        let Some(bytes) = base64(data) else {
            self.cancel_image();
            return;
        };
        if bytes.len() > WIDTH * HEIGHT * 2 - self.image.len() {
            self.cancel_image();
            return;
        }
        self.image.extend_from_slice(&bytes);
    }

    /// Show the picture loaded since `image-start`. A picture that is not a
    /// whole 240 x 320 RGB565 frame is dropped, and the panel keeps what it
    /// showed.
    fn show_image(&mut self) {
        if self.loading_image && self.image.len() == WIDTH * HEIGHT * 2 {
            for (i, p) in self.image.chunks_exact(2).enumerate() {
                let at = i * 4;
                let [r, g, b] = expand565(u16::from_be_bytes([p[0], p[1]]));
                self.fb[at..at + 3].copy_from_slice(&[r, g, b]);
            }
            self.dirty = Some((0, HEIGHT - 1));
        }
        self.cancel_image();
    }

    fn cancel_image(&mut self) {
        self.image.clear();
        self.loading_image = false;
    }

    /// A command byte: the command before it takes its parameters.
    fn command(&mut self, c: u8) {
        self.finish();
        match c {
            SWRESET => {
                let pins = (self.cs, self.sck, self.mosi, self.miso, self.dc, self.bl, self.backlight);
                *self = Self::default();
                (self.cs, self.sck, self.mosi, self.miso, self.dc, self.bl) = (pins.0, pins.1, pins.2, pins.3, pins.4, pins.5);
                self.backlight = pins.6;
            }
            SLPIN => self.asleep = true,
            SLPOUT => self.asleep = false,
            DISPOFF => self.on = false,
            DISPON => self.on = true,
            INVON | INVOFF => {
                // The IPS glass of the ES3C28P shows memory colours as
                // written after the vendor init's INVON, so this is kept for
                // `state` and does not change the picture.
                self.invert = c == INVON;
            }
            RAMWR | RAMWRC => {
                (self.x, self.y) = (self.cols.0, self.rows.0);
                self.part.clear();
            }
            _ => {}
        }
        self.cmd = Some(c);
    }

    /// One parameter or pixel byte (D/C high).
    fn data(&mut self, b: u8) {
        match self.cmd {
            Some(RAMWR | RAMWRC) => self.pixel_byte(b),
            Some(CASET | RASET) if self.args.len() < 4 => self.args.push(b),
            Some(COLMOD | MADCTL) if self.args.is_empty() => self.args.push(b),
            _ => {}
        }
    }

    /// The command under way is over: apply its parameters.
    fn finish(&mut self) {
        let a = std::mem::take(&mut self.args);
        let span = |a: &[u8]| ((usize::from(a[0]) << 8) | usize::from(a[1]), (usize::from(a[2]) << 8) | usize::from(a[3]));
        match (self.cmd, a.len()) {
            (Some(CASET), 4) => self.cols = span(&a),
            (Some(RASET), 4) => self.rows = span(&a),
            (Some(COLMOD), 1..) => self.bpp = if a[0] & 7 == 5 { 2 } else { 3 },
            (Some(MADCTL), 1..) => self.madctl = a[0],
            _ => {}
        }
    }

    fn pixel_byte(&mut self, b: u8) {
        self.part.push(b);
        if self.part.len() < self.bpp {
            return;
        }
        let p = std::mem::take(&mut self.part);
        let rgb = match p[..] {
            [hi, lo] => expand565(u16::from(hi) << 8 | u16::from(lo)),
            [r, g, b] => [r, g, b],
            _ => return,
        };
        let (x, y) = (self.x, self.y);
        // MADCTL: MV exchanges row and column, MX and MY mirror them.
        let (col, row) = if self.madctl & 0x20 != 0 { (y, x) } else { (x, y) };
        if col < WIDTH && row < HEIGHT {
            let col = if self.madctl & 0x40 != 0 { WIDTH - 1 - col } else { col };
            let row = if self.madctl & 0x80 != 0 { HEIGHT - 1 - row } else { row };
            let at = (row * WIDTH + col) * 4;
            if self.fb[at..at + 3] != rgb {
                self.fb[at..at + 3].copy_from_slice(&rgb);
                let (first, last) = self.dirty.unwrap_or((row, row));
                self.dirty = Some((first.min(row), last.max(row)));
            }
        }
        self.x += 1;
        if self.x > self.cols.1 {
            self.x = self.cols.0;
            self.y = if self.y >= self.rows.1 { self.rows.0 } else { self.y + 1 };
        }
    }
}

/// RGB565 to 8 bits per channel, as the panel shows it.
fn expand565(v: u16) -> [u8; 3] {
    let (r, g, b) = ((v >> 11) as u8, (v >> 5 & 0x3F) as u8, (v & 0x1F) as u8);
    [r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2]
}

/// Decode standard base64, with or without padding; `None` for another
/// character. The picture chunks arrive as text on the part's inputs.
fn base64(data: &str) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(data.len() * 3 / 4);
    let mut acc = 0u32;
    let mut bits = 0u32;
    for b in data.bytes() {
        let v = match b {
            b'A'..=b'Z' => b - b'A',
            b'a'..=b'z' => b - b'a' + 26,
            b'0'..=b'9' => b - b'0' + 52,
            b'+' => 62,
            b'/' => 63,
            b'=' => break,
            _ => return None,
        };
        acc = (acc << 6) | u32::from(v);
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            out.push((acc >> bits) as u8);
            acc &= (1 << bits) - 1;
        }
    }
    Some(out)
}

// A whole picture with its header (307,208 bytes) fits, and so does a
// whole-frame pixel write in one transfer.
esp_part::export_part!(Ili9341, buffer = 1048576);

#[cfg(test)]
mod tests {
    use super::*;

    fn panel() -> Ili9341 {
        let mut p = Ili9341::default();
        let pins = [(CS, 10), (SCK, 12), (MOSI, 11), (MISO, 13), (DC, 46), (BL, 45)];
        p.configure(&PartConfig { pins: pins.iter().map(|(n, p)| (n.to_string(), *p)).collect(), ..Default::default() });
        p
    }

    fn transfer(p: &mut Ili9341, tx: &[u8], data: bool, keep: bool) {
        let pin_levels = if data { 1 << 46 } else { 0 };
        let spi = SpiTransfer { tx: tx.to_vec(), cs_keep_active: keep, pin_levels, ..Default::default() };
        let request = BusRequest { op: Some(bus_request::Op::Spi(spi)), ..Default::default() };
        assert!(p.on_bus(&request).is_none(), "a write needs no answer");
    }

    fn command(p: &mut Ili9341, c: u8) {
        transfer(p, &[c], false, false);
    }

    fn params(p: &mut Ili9341, args: &[u8]) {
        transfer(p, args, true, false);
    }

    fn cmd(p: &mut Ili9341, c: u8, args: &[u8]) {
        command(p, c);
        if !args.is_empty() {
            params(p, args);
        }
    }

    /// A window and its pixels, cut inside a pixel across two transfers.
    fn fill(p: &mut Ili9341, (x0, x1): (u16, u16), (y0, y1): (u16, u16), pixel: [u8; 2]) {
        let span = |a: u16, b: u16| [a.to_be_bytes(), b.to_be_bytes()].concat();
        cmd(p, CASET, &span(x0, x1));
        cmd(p, RASET, &span(y0, y1));
        let n = usize::from(x1 - x0 + 1) * usize::from(y1 - y0 + 1);
        let pixels = pixel.repeat(n);
        command(p, RAMWR);
        let cut = pixels.len().min(1);
        transfer(p, &pixels[..cut], true, true);
        transfer(p, &pixels[cut..], true, false);
    }

    fn rendered(p: &mut Ili9341) -> (usize, usize, Vec<u8>) {
        let out = p.render().expect("something changed").to_vec();
        let word = |i: usize| usize::from(u16::from_le_bytes([out[i], out[i + 1]]));
        assert_eq!((word(4), word(6)), (WIDTH, HEIGHT));
        (word(0), word(2), out[HEADER..].to_vec())
    }

    fn lit_panel() -> Ili9341 {
        let mut p = panel();
        p.on_pins(1 << 45, 0);
        cmd(&mut p, SLPOUT, &[]);
        cmd(&mut p, DISPON, &[]);
        let _ = rendered(&mut p);
        p
    }

    #[test]
    fn it_claims_its_chip_select_and_watches_the_backlight() {
        let claims = panel().claims();
        assert!(matches!(&claims[0].what, Some(claim::What::Spi(s)) if s.cs_pin == Some(10) && s.clk_pin == Some(12) && s.mosi_pin == Some(11) && s.miso_pin == Some(13)));
        assert_eq!(claims[1], watches(1 << 45));
    }

    #[test]
    fn a_window_of_pixels_lands_and_only_its_rows_are_handed_out() {
        let mut p = lit_panel();
        fill(&mut p, (10, 11), (100, 101), [0xF8, 0x00]);
        let (first, rows, px) = rendered(&mut p);
        assert_eq!((first, rows), (100, 2));
        assert_eq!(px[10 * 4..12 * 4], [0xFF, 0, 0, 0xFF, 0xFF, 0, 0, 0xFF], "red, both pixels of the row");
        assert_eq!(px[9 * 4..10 * 4], [0, 0, 0, 0xFF], "and nothing beside the window");
        assert!(p.render().is_none(), "nothing new, nothing handed out");
    }

    #[test]
    fn the_panel_is_dark_while_off_asleep_or_unlit() {
        let mut p = panel();
        cmd(&mut p, SLPOUT, &[]);
        cmd(&mut p, DISPON, &[]);
        fill(&mut p, (0, 0), (0, 0), [0xFF, 0xFF]);
        let (_, _, px) = rendered(&mut p);
        assert_eq!(px[..4], [0, 0, 0, 0xFF], "backlight low: dark");
        p.on_pins(1 << 45, 0);
        let (first, rows, px) = rendered(&mut p);
        assert_eq!((first, rows), (0, HEIGHT), "the backlight lights the whole panel");
        assert_eq!(px[..4], [0xFF, 0xFF, 0xFF, 0xFF], "with what it holds");
        cmd(&mut p, DISPOFF, &[]);
        let (_, _, px) = rendered(&mut p);
        assert_eq!(px[..4], [0, 0, 0, 0xFF], "off: dark");
    }

    #[test]
    fn rgb666_pixels_take_three_bytes_after_colmod() {
        let mut p = lit_panel();
        cmd(&mut p, COLMOD, &[0x66]);
        cmd(&mut p, CASET, &[0, 0, 0, 0]);
        cmd(&mut p, RASET, &[0, 5, 0, 5]);
        command(&mut p, RAMWR);
        params(&mut p, &[1, 2, 3]);
        let (first, rows, px) = rendered(&mut p);
        assert_eq!((first, rows), (5, 1), "only row 5 changed");
        assert_eq!(&px[..4], &[1, 2, 3, 0xFF][..]);
    }

    #[test]
    fn madctl_rotates_and_mirrors_into_the_native_portrait_framebuffer() {
        // 0x68 = MX | MV | BGR: the landscape orientation LCDWIKI calls dir 1.
        let mut p = lit_panel();
        cmd(&mut p, MADCTL, &[0x68]);
        fill(&mut p, (0, 0), (0, 0), [0xF8, 0x00]);
        let (_, _, px) = rendered(&mut p);
        // Logical (0, 0) maps to physical column 239, row 0.
        let at = 239 * 4;
        assert_eq!(px[at..at + 4], [0xFF, 0, 0, 0xFF]);
        // 0x08 = BGR only: no mirroring, no exchange.
        cmd(&mut p, MADCTL, &[0x08]);
        fill(&mut p, (0, 0), (0, 0), [0x00, 0x1F]);
        let (_, _, px) = rendered(&mut p);
        assert_eq!(px[..4], [0, 0, 0xFF, 0xFF], "logical (0, 0) at the top left");
    }

    #[test]
    fn invert_is_kept_and_colours_are_shown_as_written() {
        let mut p = lit_panel();
        cmd(&mut p, INVON, &[]);
        fill(&mut p, (0, 0), (0, 0), [0xF8, 0x00]);
        let (_, _, px) = rendered(&mut p);
        assert_eq!(px[..4], [0xFF, 0, 0, 0xFF], "the IPS panel shows memory red as red");
        assert_eq!(p.state().unwrap().get("invert"), Some("true"));
        cmd(&mut p, INVOFF, &[]);
        assert_eq!(p.state().unwrap().get("invert"), Some("false"));
    }

    #[test]
    fn redraw_input_hands_out_the_whole_panel_again() {
        let mut p = lit_panel();
        assert!(p.render().is_none(), "nothing new after the first render");
        p.on_input("redraw");
        let (first, rows, px) = rendered(&mut p);
        assert_eq!((first, rows), (0, HEIGHT));
        assert_eq!(px.len(), WIDTH * HEIGHT * 4);
        assert!(p.render().is_none(), "redraw is handed out once");
    }

    fn base64_of(bytes: &[u8]) -> String {
        const T: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        let mut s = String::new();
        for chunk in bytes.chunks(3) {
            let b = [chunk[0], *chunk.get(1).unwrap_or(&0), *chunk.get(2).unwrap_or(&0)];
            let v = (u32::from(b[0]) << 16) | (u32::from(b[1]) << 8) | u32::from(b[2]);
            s.push(T[(v >> 18 & 63) as usize] as char);
            s.push(T[(v >> 12 & 63) as usize] as char);
            s.push(if chunk.len() > 1 { T[(v >> 6 & 63) as usize] as char } else { '=' });
            s.push(if chunk.len() > 2 { T[(v & 63) as usize] as char } else { '=' });
        }
        s
    }

    #[test]
    fn a_chunked_picture_lands_as_rgb565_and_is_handed_out_whole() {
        let mut p = lit_panel();
        let mut pixels = vec![0u8; WIDTH * HEIGHT * 2];
        pixels[..4].copy_from_slice(&[0xF8, 0x00, 0x07, 0xE0]);
        let last = (HEIGHT - 1) * WIDTH * 2;
        pixels[last..last + 4].copy_from_slice(&[0x00, 0x1F, 0xFF, 0xFF]);
        p.on_input("image-start");
        for chunk in pixels.chunks(1000) {
            p.on_input(&format!("image:{}", base64_of(chunk)));
        }
        p.on_input("image-end");
        let (first, rows, px) = rendered(&mut p);
        assert_eq!((first, rows), (0, HEIGHT));
        assert_eq!(px.len(), WIDTH * HEIGHT * 4);
        assert_eq!(px[..4], [0xFF, 0, 0, 0xFF], "red");
        assert_eq!(px[4..8], [0, 0xFF, 0, 0xFF], "green");
        let at = (HEIGHT - 1) * WIDTH * 4;
        assert_eq!(px[at..at + 4], [0, 0, 0xFF, 0xFF], "blue");
        assert_eq!(px[at + 4..at + 8], [0xFF, 0xFF, 0xFF, 0xFF], "white");
        assert!(p.render().is_none(), "shown once");
    }

    #[test]
    fn a_short_bad_or_oversized_picture_leaves_the_panel_alone() {
        let mut p = lit_panel();
        cmd(&mut p, CASET, &[0, 0, 0, 0]);
        cmd(&mut p, RASET, &[0, 0, 0, 0]);
        command(&mut p, RAMWR);
        params(&mut p, &[0xF8, 0x00]);
        let _ = rendered(&mut p);
        p.on_input("image-end");
        assert!(p.render().is_none(), "nothing was started");
        p.on_input("image-start");
        p.on_input("image:AAAA");
        p.on_input("image-end");
        assert!(p.render().is_none(), "too short: the old picture stays");
        p.on_input("image-start");
        p.on_input("image:!!!!not base64!!!!");
        p.on_input("image-end");
        assert!(p.render().is_none(), "bad base64 cancels the load");
        p.on_input("image-start");
        let whole = vec![0u8; WIDTH * HEIGHT * 2];
        p.on_input(&format!("image:{}", base64_of(&whole)));
        p.on_input("image:AAAA");
        p.on_input("image-end");
        assert!(p.render().is_none(), "too much data cancels the load");
    }

    #[test]
    fn the_init_sequence_and_state_follow_the_commands() {
        let mut p = panel();
        p.on_pins(1 << 45, 0);
        for (c, args) in [(SLPOUT, &[][..]), (MADCTL, &[0x08][..]), (COLMOD, &[0x55][..]), (DISPON, &[][..])] {
            cmd(&mut p, c, args);
        }
        let state = p.state().unwrap();
        assert_eq!(state.get("on"), Some("true"));
        assert_eq!(state.get("madctl"), Some("8"));
        assert_eq!(state.get("width"), Some("240"));
        assert_eq!(state.get("height"), Some("320"));
        assert_eq!(state.get("format"), Some("rgba-rows"));
    }
}
