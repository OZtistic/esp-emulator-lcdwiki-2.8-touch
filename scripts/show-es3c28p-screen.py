#!/usr/bin/env python3
"""Show one or more 240 x 320 PNG files on the emulated ES3C28P LCD.

Run it against a running esp-emu started with --control-tcp. Each PNG is
converted to RGB565, sent to the display part in chunks, and shown. With
--check, the tool reads the frame back and compares it with the PNG.

Run from the fork root:
  python3 scripts/show-es3c28p-screen.py --port 5556 test-screens/01-*.png
"""

from __future__ import annotations

import argparse
import base64
import socket
import struct
import sys
import zlib
from pathlib import Path

W, H = 240, 320
CHUNK = 3072  # RGB565 bytes per chunk (4096 base64 characters)


def png_rgb(path: Path) -> bytes:
    """The pixels of a 240 x 320 RGB PNG, as RGB888."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG file")
    pos = 8
    header = None
    idat = bytearray()
    while pos + 8 <= len(data):
        length, kind = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if header is None:
        raise ValueError("PNG has no IHDR")
    width, height, depth, color, _comp, _filter, interlace = header
    if width != W or height != H:
        raise ValueError(f"PNG is {width} x {height}, need {W} x {H}")
    if depth != 8 or color != 2 or interlace != 0:
        raise ValueError("need a non-interlaced 8-bit RGB PNG")
    bpp = 3
    raw = zlib.decompress(bytes(idat))
    stride = width * bpp
    if len(raw) != height * (stride + 1):
        raise ValueError("PNG data has the wrong size")
    rows = []
    prev = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        mode = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        if mode == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif mode == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif mode == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif mode == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        elif mode != 0:
            raise ValueError(f"bad PNG filter {mode}")
        rows.append(line)
        prev = line
    return b"".join(rows)


def rgb565(rgb: bytes) -> bytes:
    """RGB888 to RGB565, high byte first, as the panel takes it."""
    out = bytearray(W * H * 2)
    for i in range(W * H):
        r, g, b = rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]
        v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        out[i * 2] = v >> 8
        out[i * 2 + 1] = v & 0xFF
    return bytes(out)


def expected_rgba(pixels: bytes) -> bytes:
    """What the display part renders for an RGB565 frame."""
    out = bytearray(W * H * 4)
    for i in range(W * H):
        v = (pixels[i * 2] << 8) | pixels[i * 2 + 1]
        r = (v >> 11) & 0x1F
        g = (v >> 5) & 0x3F
        b = v & 0x1F
        out[i * 4] = (r << 3) | (r >> 2)
        out[i * 4 + 1] = (g << 2) | (g >> 4)
        out[i * 4 + 2] = (b << 3) | (b >> 2)
        out[i * 4 + 3] = 0xFF
    return bytes(out)


class Control:
    def __init__(self, port: int) -> None:
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5.0)
        self.sock.settimeout(5.0)
        self.file = self.sock.makefile("rwb", buffering=0)

    def cmd(self, line: str) -> str:
        self.file.write((line + "\n").encode())
        raw = self.file.readline()
        if not raw:
            raise RuntimeError(f"control channel closed after '{line[:40]}'")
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


def show(ctrl: Control, pixels: bytes) -> None:
    reply = ctrl.cmd("part display input image-start")
    if reply != "ok":
        raise RuntimeError(f"image-start failed: {reply!r}")
    for i in range(0, len(pixels), CHUNK):
        chunk = base64.b64encode(pixels[i:i + CHUNK]).decode("ascii")
        reply = ctrl.cmd("part display input image:" + chunk)
        if reply != "ok":
            raise RuntimeError(f"image chunk failed: {reply!r}")
    reply = ctrl.cmd("part display input image-end")
    if reply != "ok":
        raise RuntimeError(f"image-end failed: {reply!r}")


def read_frame(ctrl: Control) -> bytes:
    reply = ctrl.cmd("part display input redraw")
    if reply != "ok":
        raise RuntimeError(f"redraw failed: {reply!r}")
    reply = ctrl.cmd("part display render")
    if not reply.startswith("ok "):
        raise RuntimeError(f"display render returned no frame: {reply[:80]!r}")
    try:
        raw = bytes.fromhex(reply[3:].strip())
    except ValueError as exc:
        raise RuntimeError(f"display render is not hex: {exc}") from exc
    if len(raw) < 8:
        raise RuntimeError("display render reply is too short")
    first, count, width, height = struct.unpack_from("<4H", raw, 0)
    if (first, count, width, height) != (0, H, W, H):
        raise RuntimeError(
            f"render is first={first} rows={count} {width}x{height}, want 0/{H} {W}x{H}")
    if len(raw) != 8 + W * H * 4:
        raise RuntimeError(f"render has {len(raw) - 8} pixel bytes")
    return raw[8:]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, default=5556, help="control TCP port")
    parser.add_argument("--check", action="store_true",
                        help="read the frame back and compare it with the PNG")
    parser.add_argument("images", nargs="+", type=Path, help="240 x 320 PNG files")
    args = parser.parse_args()

    failed = False
    ctrl = None
    try:
        ctrl = Control(args.port)
        for path in args.images:
            try:
                pixels = rgb565(png_rgb(path))
                show(ctrl, pixels)
                if args.check:
                    frame = read_frame(ctrl)
                    want = expected_rgba(pixels)
                    if frame != want:
                        for i in range(W * H):
                            at = i * 4
                            if frame[at:at + 4] != want[at:at + 4]:
                                raise RuntimeError(
                                    f"pixel ({i % W}, {i // W}) is "
                                    f"{tuple(frame[at:at + 4])}, want "
                                    f"{tuple(want[at:at + 4])}")
                        raise RuntimeError("frame is wrong")
                print(("PASS  " if args.check else "SHOWN  ") + str(path))
            except (OSError, ValueError, RuntimeError) as exc:
                failed = True
                print(f"FAIL  {path}: {exc}")
    except OSError as exc:
        print(f"FAIL  could not connect to 127.0.0.1:{args.port}: {exc}")
        return 1
    finally:
        if ctrl is not None:
            ctrl.close()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
