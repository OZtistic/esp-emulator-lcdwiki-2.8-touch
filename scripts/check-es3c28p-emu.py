#!/usr/bin/env python3
"""Headless end-to-end checks for the ES3C28P demo in esp-emu.

Run this inside WSL from a staged folder that has:
  lcdwiki_es3c28p_demo.bin, board.json, card.img and the five *.wasm parts.

It starts esp-emu, drives the control channel, and checks UART stages,
test-screen frames (boot, 2 s timer and touch tap), touch, battery, LED,
codec (speaker and muted microphone), SD card and the recorded melody.
Exit status 0 means every check passed.
"""

from __future__ import annotations

import argparse
import array
import base64
import hashlib
import math
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import sys
import time
import wave

W, H = 240, 320

EXPECTED_STAGES = [
    "boot",
    "display ready",
    "touch ready",
    "audio ready",
    "led ready",
    "led set",
    "tone done",
    "sd ready",
    "battery ready",
    "ready",
]

MELODY = [
    (523, 300), (659, 300), (784, 300), (1047, 450),
    (784, 300), (659, 300), (784, 300), (659, 300),
    (698, 300), (784, 300), (523, 600),
]
MELODY_MS = sum(ms for _, ms in MELODY)
MELODY_RATE = 16000


def rgba565(colour: int) -> bytes:
    r = (colour >> 11) & 0x1F
    g = (colour >> 5) & 0x3F
    b = colour & 0x1F
    return bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4),
                  (b << 3) | (b >> 2), 255))


TOUCH_X, TOUCH_Y = 120, 160
SCREEN_RE = re.compile(r"^SCREEN: (\d+)/(\d+) (\S+)$")


def make_image_pixels() -> bytes:
    """A 240 x 320 RGB565 picture: four quadrants, high byte first."""
    row_top = b"".join(
        bytes((0xF8, 0x00)) if x < W // 2 else bytes((0x07, 0xE0))
        for x in range(W))
    row_bot = b"".join(
        bytes((0x00, 0x1F)) if x < W // 2 else bytes((0xFF, 0xFF))
        for x in range(W))
    return row_top * (H // 2) + row_bot * (H - H // 2)


def make_image_rows() -> bytes:
    row_top = b"".join(
        rgba565(0xF800 if x < W // 2 else 0x07E0) for x in range(W))
    row_bot = b"".join(
        rgba565(0x001F if x < W // 2 else 0xFFFF) for x in range(W))
    return row_top * (H // 2) + row_bot * (H - H // 2)


IMAGE_PIXELS = make_image_pixels()
EXPECTED_IMAGE_ROWS = make_image_rows()


class CheckFailure(Exception):
    pass


class Checks:
    def __init__(self) -> None:
        self.passed = 0
        self.failures: list[str] = []

    def check(self, condition: bool, name: str, detail: str = "") -> bool:
        if condition:
            self.passed += 1
            print(f"PASS  {name}")
        else:
            self.failures.append(name)
            print(f"FAIL  {name}" + (f": {detail}" if detail else ""))
        return bool(condition)


class Control:
    def __init__(self, port: int) -> None:
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=2.0)
        self.sock.settimeout(2.0)
        self.file = self.sock.makefile("rwb", buffering=0)

    def cmd(self, line: str) -> str:
        try:
            self.file.write((line + "\n").encode())
            raw = self.file.readline()
        except OSError as exc:
            raise CheckFailure(f"control command '{line}' failed: {exc}") from exc
        if not raw:
            raise CheckFailure(f"control channel closed after '{line}'")
        return raw.decode("utf-8", "replace").strip()

    def close(self) -> None:
        try:
            self.file.close()
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


class Render:
    __slots__ = ("first", "count", "width", "height", "pixels")

    def __init__(self, first: int, count: int, width: int, height: int,
                 pixels: bytes) -> None:
        self.first = first
        self.count = count
        self.width = width
        self.height = height
        self.pixels = pixels


def parse_render(reply: str) -> Render | None:
    if reply == "ok":
        return None
    if not reply.startswith("ok "):
        raise CheckFailure(f"display render failed: {reply[:120]!r}")
    hexdata = reply[3:].strip()
    if not hexdata:
        raise CheckFailure("display render returned no data")
    try:
        raw = bytes.fromhex(hexdata)
    except ValueError as exc:
        raise CheckFailure(f"display render data is not hex: {exc}") from exc
    if len(raw) < 8:
        raise CheckFailure(f"display render is too short: {len(raw)} bytes")
    first, count, width, height = struct.unpack_from("<4H", raw, 0)
    if width != W or height != H:
        raise CheckFailure(f"display render is {width}x{height}, want {W}x{H}")
    wanted = 8 + count * width * 4
    if len(raw) != wanted:
        raise CheckFailure(
            f"display render has {len(raw)} bytes, want {wanted} for {count} rows")
    return Render(first, count, width, height, raw[8:])


def parse_fields(reply: str) -> dict[str, str]:
    fields: dict[str, str] = {}
    if not reply.startswith("ok"):
        return fields
    for token in reply.split()[1:]:
        if "=" in token:
            key, value = token.split("=", 1)
            fields[key] = value
    return fields


def read_log(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8", errors="replace").replace(
            "\r\n", "\n").replace("\r", "\n")
    except OSError:
        return ""


def load_screens(path: Path) -> list[tuple[str, str]]:
    screens: list[tuple[str, str]] = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.strip():
            digest, name = line.split(None, 1)
            screens.append((name.strip(), digest))
    return screens


def screen_events(log_path: Path) -> list[tuple[int, int, str]]:
    events: list[tuple[int, int, str]] = []
    for line in read_log(log_path).splitlines():
        match = SCREEN_RE.match(line.strip())
        if match:
            events.append((int(match.group(1)), int(match.group(2)),
                           match.group(3)))
    return events


def wait_next_screen(log_path: Path, after: int, timeout: float,
                     what: str) -> tuple[int, int, str]:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        events = screen_events(log_path)
        if len(events) > after:
            return events[after]
        time.sleep(0.02)
    raise CheckFailure(f"timed out after {timeout:g}s waiting for {what}")


def check_screen_frame(checks: Checks, ctrl: Control, index: int,
                       screens: list[tuple[str, str]], label: str) -> None:
    if ctrl.cmd("part display input redraw") != "ok":
        raise CheckFailure("display redraw failed")
    reply = ctrl.cmd("part display render")
    frame = parse_render(reply)
    if frame is None:
        checks.check(False, label, "got 'ok' (no changed rows)")
        return
    name, digest = screens[index - 1]
    got = hashlib.sha256(frame.pixels).hexdigest()
    ok = frame.first == 0 and frame.count == H and got == digest
    checks.check(ok, label,
                 f"screen {index} {name}: first={frame.first} "
                 f"count={frame.count} sha={got[:12]} want={digest[:12]}")


def wait_log(proc: subprocess.Popen, log_path: Path, pattern: str,
             timeout: float, what: str) -> None:
    deadline = time.monotonic() + timeout
    regex = re.compile(pattern, re.MULTILINE)
    while time.monotonic() < deadline:
        if regex.search(read_log(log_path)):
            return
        rc = proc.poll()
        if rc is not None:
            if regex.search(read_log(log_path)):
                return
            raise CheckFailure(f"emulator exited (code {rc}) before {what}")
        time.sleep(0.02)
    raise CheckFailure(f"timed out after {timeout:g}s waiting for {what}")


def wait_log_check(checks: Checks, proc: subprocess.Popen, log_path: Path,
                   pattern: str, timeout: float, label: str, what: str) -> bool:
    try:
        wait_log(proc, log_path, pattern, timeout, what)
        checks.check(True, label)
        return True
    except CheckFailure as exc:
        checks.check(False, label, str(exc))
        return False


def wait_touch_state(ctrl: Control, touched: bool, timeout: float = 1.5) -> str:
    deadline = time.monotonic() + timeout
    reply = ""
    while time.monotonic() < deadline:
        reply = ctrl.cmd("part touch state")
        fields = parse_fields(reply)
        if (fields.get("in_reset") == "false" and
                fields.get("touched") == ("true" if touched else "false")):
            if (not touched or
                    (fields.get("x") == str(TOUCH_X) and
                     fields.get("y") == str(TOUCH_Y))):
                return reply
        time.sleep(0.02)
    return reply


def battery_matches(fields: dict[str, str], adc: str, battery: str) -> bool:
    return (fields.get("adc_mv") == adc and
            fields.get("battery_mv") == battery and
            fields.get("ocv_mv") == battery and
            fields.get("load_ma") == "0" and
            fields.get("drop_mv") == "0" and
            fields.get("resistance_mohm") == "150")


def wait_battery_state(ctrl: Control, adc: str, battery: str,
                       timeout: float = 1.0) -> str:
    deadline = time.monotonic() + timeout
    reply = ""
    while time.monotonic() < deadline:
        reply = ctrl.cmd("part battery state")
        if battery_matches(parse_fields(reply), adc, battery):
            return reply
        time.sleep(0.02)
    return reply


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def check_audio(checks: Checks, wav_path: Path) -> None:
    if not wav_path.is_file():
        checks.check(False, "tone.wav was written", f"{wav_path} not found")
        return
    checks.check(True, "tone.wav was written")
    try:
        with wave.open(str(wav_path), "rb") as wav:
            channels = wav.getnchannels()
            width = wav.getsampwidth()
            rate = wav.getframerate()
            comp = wav.getcomptype()
            frames = wav.getnframes()
            data = wav.readframes(frames)
    except Exception as exc:  # noqa: BLE001 - report any WAV damage as a failure
        checks.check(False, "tone.wav is a valid WAV file", str(exc))
        return

    checks.check(
        comp == "NONE" and width == 2 and channels == 1 and rate == MELODY_RATE,
        "tone.wav is mono 16-bit PCM at 16000 Hz",
        f"got {channels} ch, {width * 8} bit, {rate} Hz, {comp}",
    )
    if width != 2 or channels != 1 or len(data) != frames * 2:
        checks.check(False, "tone.wav sample data has the expected size",
                     f"{len(data)} bytes for {frames} frames")
        return

    samples = array.array("h")
    samples.frombytes(data)
    if sys.byteorder != "little":
        samples.byteswap()

    checks.check(frames >= 4 * rate, "tone.wav covers the whole melody",
                 f"only {frames / rate:.2f}s recorded")
    if not samples:
        checks.check(False, "tone.wav contains audio", "file has no samples")
        return

    peak = max(max(samples), -min(samples))
    checks.check(5000 <= peak <= 7000,
                 "tone.wav peak matches the firmware amplitude 6000",
                 f"peak {peak}")

    threshold = 50
    first = next((i for i, v in enumerate(samples)
                  if v > threshold or v < -threshold), None)
    last = next((i for i in range(len(samples) - 1, -1, -1)
                 if samples[i] > threshold or samples[i] < -threshold), None)
    if first is None or last is None:
        checks.check(False, "tone.wav contains audio", "all samples are silent")
        return

    active_end = last + 1
    duration = (active_end - first) / rate
    expected_duration = MELODY_MS / 1000.0
    checks.check(abs(duration - expected_duration) <= 0.15,
                 "tone.wav melody lasts about 3.75s",
                 f"active audio lasts {duration:.3f}s")

    # Ignore the fade edges, then check that the rest of the recording is quiet.
    quiet_before = samples[:max(0, first - int(0.02 * rate))]
    quiet_after = samples[min(len(samples), active_end + int(0.02 * rate)):]
    before_peak = max((abs(v) for v in quiet_before), default=0)
    after_peak = max((abs(v) for v in quiet_after), default=0)
    checks.check(before_peak < 10 and after_peak < 10,
                 "tone.wav is silent outside the melody",
                 f"peaks before={before_peak}, after={after_peak}")

    offset_ms = 0
    details: list[str] = []
    frequencies: list[float] = []
    notes_ok = True
    for index, (want_hz, note_ms) in enumerate(MELODY, 1):
        t0 = first + int((offset_ms + 20) * rate / 1000)
        t1 = first + int((offset_ms + note_ms - 20) * rate / 1000)
        offset_ms += note_ms
        segment = samples[t0:t1]
        if len(segment) < rate // 10:
            notes_ok = False
            details.append(f"note {index} too short")
            continue
        note_peak = max(max(segment), -min(segment))
        rms = math.sqrt(sum(v * v for v in segment) / len(segment))
        crossings: list[float] = []
        prev = segment[0]
        for i in range(1, len(segment)):
            cur = segment[i]
            if prev <= 0 < cur:
                crossings.append((i - 1) + (-prev) / (cur - prev))
            prev = cur
        if len(crossings) < 10:
            freq = 0.0
        else:
            freq = (len(crossings) - 1) * rate / (crossings[-1] - crossings[0])
        frequencies.append(freq)
        tolerance = max(12.0, want_hz * 0.03)
        if (note_peak < 3000 or rms < 1500 or
                abs(freq - want_hz) > tolerance):
            notes_ok = False
            details.append(
                f"note {index} want {want_hz} Hz: got {freq:.1f} Hz, "
                f"peak {note_peak}, rms {rms:.0f}")
    checks.check(notes_ok, "tone.wav plays all 11 melody notes at the right pitches",
                 "; ".join(details))
    if notes_ok:
        print("      measured notes (Hz): " +
              ", ".join(f"{freq:.0f}" for freq in frequencies))
    print(f"      audio: peak {peak}, active {duration:.3f}s, "
          f"{frames / rate:.2f}s total")


def run_checks(args: argparse.Namespace, checks: Checks) -> int:
    log_path = Path(args.log)
    started = time.monotonic()
    proc: subprocess.Popen | None = None
    log_handle = None
    ctrl: Control | None = None

    try:
        emu = shutil.which("esp-emu")
        if emu is None:
            local = Path.home() / ".local" / "bin" / "esp-emu"
            if local.is_file():
                emu = str(local)
        if emu is None:
            raise CheckFailure("esp-emu not found (PATH or ~/.local/bin/esp-emu)")

        for name in (args.firmware, args.board, "card.img", args.hashes):
            if not Path(name).is_file():
                raise CheckFailure(f"missing run file: {name}")
        screens = load_screens(Path(args.hashes))
        if not screens:
            raise CheckFailure("screens.sha256 has no screens")
        wav_path = Path(args.wav)
        wav_path.unlink(missing_ok=True)
        log_path.unlink(missing_ok=True)

        log_handle = open(log_path, "wb")
        port = free_port()
        command = [
            emu, "--chip", "esp32s3",
            "--firmware", args.firmware,
            "--psram-size", "8M",
            "--cosim-board", args.board,
            "--control-tcp", f"127.0.0.1:{port}",
            "--part-wav", f"codec={args.wav}",
            "--timeout", f"{args.run_timeout:g}s",
        ]
        proc = subprocess.Popen(command, stdin=subprocess.DEVNULL,
                                stdout=log_handle, stderr=subprocess.STDOUT)

        deadline = time.monotonic() + args.boot_timeout
        while time.monotonic() < deadline:
            rc = proc.poll()
            if rc is not None:
                raise CheckFailure(
                    f"emulator exited during startup (code {rc})\n"
                    + "\n".join(read_log(log_path).splitlines()[-25:]))
            try:
                ctrl = Control(port)
                break
            except OSError:
                time.sleep(0.05)
        if ctrl is None:
            raise CheckFailure("could not connect to the emulator control port")

        wait_log(proc, log_path, r"^STAGE: audio ready$", args.boot_timeout,
                 "STAGE: audio ready")
        playing_reply = ""
        playing_fields: dict[str, str] = {}
        deadline = time.monotonic() + 2.0
        while time.monotonic() < deadline:
            playing_reply = ctrl.cmd("part codec state")
            playing_fields = parse_fields(playing_reply)
            if playing_fields.get("playing") == "true":
                break
            time.sleep(0.02)
        checks.check(playing_fields.get("playing") == "true",
                     "codec state shows playback while the melody plays",
                     f"got {playing_reply!r}")
        if playing_fields.get("playing") == "true":
            checks.check(playing_fields.get("play-hz") == "16000",
                         "codec plays at 16000 Hz",
                         f"got {playing_fields.get('play-hz')!r}")
            checks.check(playing_fields.get("muted") == "false",
                         "codec is not muted",
                         f"got {playing_fields.get('muted')!r}")
            checks.check(playing_fields.get("record-hz") == "16000",
                         "microphone receiver runs at 16000 Hz",
                         f"got {playing_fields.get('record-hz')!r}")
            checks.check(playing_fields.get("mic-enabled") == "true",
                         "microphone hardware is enabled",
                         f"got {playing_fields.get('mic-enabled')!r}")
            checks.check(playing_fields.get("mic-muted") == "true",
                         "microphone is muted",
                         f"got {playing_fields.get('mic-muted')!r}")
            try:
                level = float(playing_fields.get("level-dbfs", "-999"))
            except ValueError:
                level = -999.0
            checks.check(level > -60,
                         "codec reports nonzero audio level while playing",
                         f"level-dbfs={playing_fields.get('level-dbfs')!r}")

        wait_log(proc, log_path, r"^STAGE: ready$", args.boot_timeout,
                 "STAGE: ready")

        events = screen_events(log_path)
        checks.check(len(events) >= 1 and
                     events[0] == (1, len(screens), screens[0][0]),
                     f"boot shows screen 1 of {len(screens)}",
                     f"got {events[:2]} ({len(screens)} screens)")
        check_screen_frame(checks, ctrl, 1, screens,
                           "screen 1 frame matches the first test screen")
        reply = ctrl.cmd("part display render")
        checks.check(reply == "ok", "display render returns no change when idle",
                     f"got {reply[:80]!r}")

        checks.check(ctrl.cmd("part list") ==
                     "ok display touch codec led battery",
                     "part list has display touch codec led battery",
                     f"got {ctrl.cmd('part list')!r}")

        reply = ctrl.cmd("part display state")
        expected = ("ok asleep=false backlight=true format=rgba-rows "
                    "height=320 invert=true madctl=8 on=true width=240")
        checks.check(reply == expected, "display state is on, 240x320, rotated 8",
                     f"got {reply!r}")

        reply = ctrl.cmd("part touch state")
        checks.check(reply == "ok in_reset=false touched=false",
                     "touch state starts released", f"got {reply!r}")

        reply = ctrl.cmd("part battery state")
        checks.check(battery_matches(parse_fields(reply), "1850", "3700"),
                     "battery state starts at 1850/3700 mV", f"got {reply!r}")

        reply = ctrl.cmd("part led state")
        led = parse_fields(reply)
        checks.check(led.get("0") == "#001000" and led.get("pixels") == "1" and
                     led.get("frames") == "1",
                     "LED state is one pixel with colour #001000",
                     f"got {reply!r}")

        reply = ctrl.cmd("part codec state")
        codec = parse_fields(reply)
        checks.check(codec.get("playing") == "false" and
                     codec.get("play-hz") == "16000" and
                     codec.get("muted") == "false" and
                     codec.get("amplifier") == "true" and
                     codec.get("volume-db") == "0" and
                     codec.get("record-hz") == "16000" and
                     codec.get("mic-enabled") == "true" and
                     codec.get("mic-muted") == "true",
                     "codec stopped after the melody; microphone stays on and muted",
                     f"got {reply!r}")

        reply = ctrl.cmd("part codec input set:mic-muted=0")
        checks.check(reply == "ok", "codec microphone can be unmuted", f"got {reply!r}")
        reply = ctrl.cmd("part codec state")
        fields = parse_fields(reply)
        checks.check(fields.get("mic-enabled") == "true" and
                     fields.get("mic-muted") == "false",
                     "codec state shows the microphone on after unmute",
                     f"got {reply!r}")
        reply = ctrl.cmd("part codec input set:mic-muted=1")
        checks.check(reply == "ok", "codec microphone can be muted again",
                     f"got {reply!r}")
        reply = ctrl.cmd("part codec state")
        fields = parse_fields(reply)
        checks.check(fields.get("mic-enabled") == "true" and
                     fields.get("mic-muted") == "true",
                     "codec state shows the microphone muted again",
                     f"got {reply!r}")

        # The 2 s timer shows the next screen.
        before = len(screen_events(log_path))
        event = wait_next_screen(log_path, before, 3.5,
                                 "the 2 s timer to show the next screen")
        step = 1 % len(screens)
        checks.check(event == (step + 1, len(screens), screens[step][0]),
                     f"2 s timer shows screen {step + 1}", f"got {event!r}")
        check_screen_frame(checks, ctrl, step + 1, screens,
                           f"screen {step + 1} frame matches after the 2 s timer")

        # A touch down moves to the next screen at once.
        before = len(screen_events(log_path))
        reply = ctrl.cmd(f"part touch input down:{TOUCH_X},{TOUCH_Y}")
        checks.check(reply == "ok", "touch down at 120,160 is accepted",
                     f"got {reply!r}")
        reply = wait_touch_state(ctrl, True)
        fields = parse_fields(reply)
        checks.check(fields.get("in_reset") == "false" and
                     fields.get("touched") == "true" and
                     fields.get("x") == str(TOUCH_X) and
                     fields.get("y") == str(TOUCH_Y),
                     "touch state is touched=true at 120,160 while finger is down",
                     f"got {reply!r}")
        wait_log_check(checks, proc, log_path,
                       rf"^TOUCH: x={TOUCH_X} y={TOUCH_Y}$", 2.0,
                       "UART logs TOUCH: x=120 y=160",
                       "the touch down UART line")
        event = wait_next_screen(log_path, before, 1.0,
                                 "a tap to show the next screen")
        step = (step + 1) % len(screens)
        checks.check(event == (step + 1, len(screens), screens[step][0]),
                     f"a tap shows screen {step + 1}", f"got {event!r}")
        check_screen_frame(checks, ctrl, step + 1, screens,
                           f"screen {step + 1} frame matches after the tap")
        reply = ctrl.cmd("part touch input up")
        checks.check(reply == "ok", "touch up is accepted", f"got {reply!r}")
        reply = wait_touch_state(ctrl, False)
        fields = parse_fields(reply)
        checks.check(fields.get("in_reset") == "false" and
                     fields.get("touched") == "false",
                     "touch state is touched=false after release",
                     f"got {reply!r}")
        wait_log_check(checks, proc, log_path, r"^TOUCH: released$", 2.0,
                       "UART logs TOUCH: released", "the touch release UART line")

        # Display image input: a whole RGB565 picture arrives in chunks.
        reply = ctrl.cmd("part display input image-start")
        checks.check(reply == "ok", "display image input starts",
                     f"got {reply!r}")
        for offset in range(0, len(IMAGE_PIXELS), 3072):
            chunk = base64.b64encode(
                IMAGE_PIXELS[offset:offset + 3072]).decode("ascii")
            reply = ctrl.cmd("part display input image:" + chunk)
            if reply != "ok":
                break
        checks.check(reply == "ok", "display image chunks are accepted",
                     f"got {reply!r}")
        reply = ctrl.cmd("part display input image-end")
        checks.check(reply == "ok", "display image input ends",
                     f"got {reply!r}")
        ctrl.cmd("part display input redraw")
        reply = ctrl.cmd("part display render")
        frame = parse_render(reply)
        if frame is None:
            checks.check(False, "display shows the loaded image",
                         "got 'ok' (no changed rows)")
        else:
            checks.check(frame.first == 0 and frame.count == H,
                         "loaded image frame covers all 320 rows",
                         f"first={frame.first}, count={frame.count}")
            checks.check(frame.pixels == EXPECTED_IMAGE_ROWS,
                         "loaded image frame matches the RGB565 picture",
                         f"frame is {len(frame.pixels)} bytes")

        # Battery: change the cell voltage; the firmware re-reads every 5 s.
        reply = ctrl.cmd("part battery input set:voltage=3.6")
        checks.check(reply == "ok", "battery voltage can be set to 3.6 V",
                     f"got {reply!r}")
        reply = wait_battery_state(ctrl, "1800", "3600")
        checks.check(battery_matches(parse_fields(reply), "1800", "3600"),
                     "battery part reads 1800/3600 mV after the change",
                     f"got {reply!r}")
        wait_log_check(checks, proc, log_path,
                       r"^BATTERY: adc_mv=1800 battery_mv=3600$", 8.0,
                       "UART logs BATTERY: adc_mv=1800 battery_mv=3600",
                       "the changed battery UART line")
        reply = ctrl.cmd("part battery state")
        checks.check(battery_matches(parse_fields(reply), "1800", "3600"),
                     "battery state stays at 1800/3600 mV",
                     f"got {reply!r}")

        # Battery vs USB power: the same load drops the cell only on battery.
        reply = ctrl.cmd("part battery input set:load-ma=355")
        checks.check(reply == "ok", "battery load can be set to 355 mA",
                     f"got {reply!r}")
        reply = ctrl.cmd("part battery state")
        fields = parse_fields(reply)
        checks.check(fields.get("usb_power") == "false" and
                     fields.get("load_ma") == "355" and
                     fields.get("drop_mv") == "53" and
                     fields.get("battery_mv") == "3547" and
                     fields.get("adc_mv") == "1774",
                     "battery power drops 3.6 V by 53 mV under 355 mA",
                     f"got {reply!r}")
        reply = ctrl.cmd("part battery input set:usb-power=1")
        checks.check(reply == "ok", "battery USB power can be selected",
                     f"got {reply!r}")
        reply = ctrl.cmd("part battery state")
        fields = parse_fields(reply)
        checks.check(fields.get("usb_power") == "true" and
                     fields.get("load_ma") == "0" and
                     fields.get("drop_mv") == "0" and
                     fields.get("battery_mv") == "3600" and
                     fields.get("adc_mv") == "1800",
                     "USB power removes the cell drop under 355 mA",
                     f"got {reply!r}")
        reply = ctrl.cmd("part battery input set:usb-power=0")
        checks.check(reply == "ok", "battery power can be selected again",
                     f"got {reply!r}")
        reply = ctrl.cmd("part battery state")
        fields = parse_fields(reply)
        checks.check(fields.get("usb_power") == "false" and
                     fields.get("load_ma") == "355" and
                     fields.get("drop_mv") == "53" and
                     fields.get("battery_mv") == "3547" and
                     fields.get("adc_mv") == "1774",
                     "battery power restores the stored 355 mA load drop",
                     f"got {reply!r}")
        reply = ctrl.cmd("part battery input set:load-ma=0")
        checks.check(reply == "ok", "battery load can be cleared",
                     f"got {reply!r}")
        reply = wait_battery_state(ctrl, "1800", "3600")
        checks.check(battery_matches(parse_fields(reply), "1800", "3600"),
                     "battery state returns to 1800/3600 mV after the load test",
                     f"got {reply!r}")

        reply = ctrl.cmd("part clock")
        clock = re.fullmatch(r"ok (\d+)", reply)
        checks.check(clock is not None and int(clock.group(1)) > 4000,
                     "emulated clock has advanced", f"got {reply!r}")

        # Wait for the emulator to exit cleanly at its --timeout.
        remaining = max(5.0, args.run_timeout + 5.0 - (time.monotonic() - started))
        try:
            rc = proc.wait(timeout=remaining)
        except subprocess.TimeoutExpired:
            checks.check(False, "emulator exits at its timeout",
                         f"still running after {remaining:g}s")
            proc.kill()
            rc = proc.wait()
        checks.check(rc == 0, "emulator exits with code 0 at its timeout",
                     f"exit code {rc}")
        log_handle.close()
        log_handle = None

        text = read_log(log_path)
        lines = [line.strip() for line in text.splitlines()]

        stages = [line[len("STAGE:"):].strip() for line in lines
                  if line.startswith("STAGE:")]
        missing = [stage for stage in EXPECTED_STAGES if stage not in stages]
        checks.check(not missing, "all expected STAGE lines are present",
                     f"missing {missing}; got {stages}")
        checks.check(stages == EXPECTED_STAGES,
                     "STAGE lines are complete and in order",
                     f"got {stages}")

        checks.check("SD: mounted 4 MiB" in lines,
                     "SD card mounts as 4 MiB", "no 'SD: mounted 4 MiB' line")
        checks.check("SD: file hello.txt" in lines,
                     "SD card lists hello.txt", "no 'SD: file hello.txt' line")

        checks.check(f"TOUCH: x={TOUCH_X} y={TOUCH_Y}" in lines,
                     "UART log has the touch down line",
                     "no 'TOUCH: x=120 y=160' line")
        checks.check("TOUCH: released" in lines,
                     "UART log has the touch release line",
                     "no 'TOUCH: released' line")

        battery_lines = [line for line in lines if line.startswith("BATTERY: ")]
        checks.check("BATTERY: adc_mv=1850 battery_mv=3700" in battery_lines,
                     "UART log has the initial battery line",
                     f"got {battery_lines}")
        checks.check("BATTERY: adc_mv=1800 battery_mv=3600" in battery_lines,
                     "UART log has the changed battery line",
                     f"got {battery_lines}")

        checks.check("Timeout reached after" in text,
                     "emulator log shows the timeout exit",
                     "no 'Timeout reached after' line")
        errors = [line for line in lines if re.search(
            r"(?i)(\[ERROR|^ERROR:|ESP_ERROR_CHECK failed|Guru Meditation|"
            r"panic'ed|abort\(\))", line)]
        checks.check(not errors, "no firmware errors or panics in the log",
                     "; ".join(errors[:3]))

        check_audio(checks, wav_path)
    except CheckFailure as exc:
        checks.check(False, "emulator check run", str(exc))
        if log_path.is_file():
            tail = read_log(log_path).splitlines()[-40:]
            if tail:
                print("--- last 40 lines of emulator log ---")
                for line in tail:
                    print(line)
    finally:
        if ctrl is not None:
            ctrl.close()
        if proc is not None and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        if log_handle is not None:
            log_handle.close()

    if checks.failures:
        print(f"\nFAILED: {len(checks.failures)} check(s) failed, "
              f"{checks.passed} passed")
        for name in checks.failures:
            print(f"  - {name}")
        return 1
    print(f"\nPASSED: {checks.passed} checks passed")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--firmware", default="lcdwiki_es3c28p_demo.bin")
    parser.add_argument("--board", default="board.json")
    parser.add_argument("--wav", default="tone.wav")
    parser.add_argument("--log", default="emu.log")
    parser.add_argument("--hashes", default="screens.sha256",
                        help="screen frame hash list from the firmware build")
    parser.add_argument("--run-timeout", type=float, default=20.0,
                        help="emulator --timeout in seconds")
    parser.add_argument("--boot-timeout", type=float, default=15.0,
                        help="seconds to wait for boot stages")
    args = parser.parse_args()
    return run_checks(args, Checks())


if __name__ == "__main__":
    sys.exit(main())
