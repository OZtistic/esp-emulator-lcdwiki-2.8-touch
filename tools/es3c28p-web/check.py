#!/usr/bin/env python3
"""Local browser checks for the staged ES3C28P web app.

Open the page in a headless Chromium browser, click the main controls, and
print PASS or FAIL for each check. Needs only Python and Edge, Chrome, or
Brave. Set ES3C28P_BROWSER to use a browser path that is not found.
"""

import base64
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

WEB_DIR = Path(__file__).resolve().parent
WWW = WEB_DIR / "www"


class WebSocket:
    """Small WebSocket client for the browser DevTools protocol."""

    def __init__(self, url):
        rest = url.split("://", 1)[1]
        hostport, path = rest.split("/", 1)
        host, port = hostport.split(":")
        self.sock = socket.create_connection((host, int(port)), timeout=30)
        key = base64.b64encode(os.urandom(16)).decode()
        request = (
            f"GET /{path} HTTP/1.1\r\nHost: {hostport}\r\n"
            "Upgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n"
        )
        self.sock.sendall(request.encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            buf += self.sock.recv(4096)
        head, self.buf = buf.split(b"\r\n\r\n", 1)
        if b" 101 " not in head.split(b"\r\n", 1)[0]:
            raise RuntimeError("browser refused the DevTools connection")
        self.next_id = 0

    def _read(self, n):
        while len(self.buf) < n:
            chunk = self.sock.recv(max(4096, n - len(self.buf)))
            if not chunk:
                raise RuntimeError("browser closed the DevTools connection")
            self.buf += chunk
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def _send_frame(self, opcode, data):
        header = bytearray([0x80 | opcode])
        n = len(data)
        if n < 126:
            header.append(0x80 | n)
        elif n < 65536:
            header.append(0x80 | 126)
            header += struct.pack(">H", n)
        else:
            header.append(0x80 | 127)
            header += struct.pack(">Q", n)
        mask = os.urandom(4)
        header += mask
        self.sock.sendall(bytes(header) + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def _recv_message(self):
        parts = []
        while True:
            b0, b1 = self._read(2)
            opcode, n = b0 & 0x0F, b1 & 0x7F
            if n == 126:
                n = struct.unpack(">H", self._read(2))[0]
            elif n == 127:
                n = struct.unpack(">Q", self._read(8))[0]
            mask = self._read(4) if b1 & 0x80 else None
            payload = self._read(n)
            if mask:
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
            if opcode == 9:
                self._send_frame(10, payload)
            elif opcode == 8:
                raise RuntimeError("browser closed the DevTools connection")
            elif opcode in (0, 1, 2):
                parts.append(payload)
                if b0 & 0x80:
                    return b"".join(parts).decode()

    def call(self, method, params=None):
        self.next_id += 1
        mid = self.next_id
        self._send_frame(1, json.dumps({"id": mid, "method": method, "params": params or {}}).encode())
        while True:
            msg = json.loads(self._recv_message())
            if msg.get("id") == mid:
                if "error" in msg:
                    raise RuntimeError(f"{method}: {msg['error'].get('message', msg['error'])}")
                return msg.get("result", {})


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def evaluate(cdp, expression):
    result = cdp.call(
        "Runtime.evaluate",
        {"expression": expression, "awaitPromise": True, "returnByValue": True},
    )
    if result.get("exceptionDetails"):
        details = result["exceptionDetails"]
        raise RuntimeError(details.get("exception", {}).get("description") or details.get("text"))
    return result.get("result", {}).get("value")


def wait_for(cdp, expression, label, timeout=20):
    end = time.time() + timeout
    last = None
    while time.time() < end:
        try:
            value = evaluate(cdp, expression)
            if value:
                return value
        except Exception as exc:
            last = exc
        time.sleep(0.12)
    raise AssertionError(f"timeout waiting for {label}" + (f": {last}" if last else ""))


def make_test_card(path):
    """Make a small valid FAT16 image with one hello.txt file."""
    total = 4 * 1024 * 1024
    sectors = total // 512
    fat_sectors, root_entries, root_sectors = 32, 512, 32
    data_start = 1 + 2 * fat_sectors + root_sectors
    img = bytearray(total)
    img[0:3] = b"\xeb\x3c\x90"
    img[3:11] = b"MSDOS5.0"
    struct.pack_into("<H", img, 11, 512)
    img[13] = 1
    struct.pack_into("<H", img, 14, 1)
    img[16] = 2
    struct.pack_into("<H", img, 17, root_entries)
    struct.pack_into("<H", img, 19, sectors)
    img[21] = 0xF8
    struct.pack_into("<H", img, 22, fat_sectors)
    struct.pack_into("<H", img, 24, 63)
    struct.pack_into("<H", img, 26, 255)
    img[36] = 0x80
    img[38] = 0x29
    struct.pack_into("<I", img, 39, 0x45533343)
    img[43:54] = b"ES3C28P    "
    img[54:62] = b"FAT16   "
    img[510:512] = b"\x55\xaa"
    for number in (1, 2):
        off = (1 + (number - 1) * fat_sectors) * 512
        struct.pack_into("<H", img, off, 0xFFF8)
        struct.pack_into("<H", img, off + 2, 0xFFFF)
        struct.pack_into("<H", img, off + 4, 0xFFFF)
    entry = bytearray(32)
    entry[0:11] = b"HELLO   TXT"
    entry[11] = 0x20
    struct.pack_into("<H", entry, 26, 2)
    struct.pack_into("<I", entry, 28, 6)
    root = (1 + 2 * fat_sectors) * 512
    img[root:root + 32] = entry
    img[data_start * 512:data_start * 512 + 6] = b"hello\n"
    path.write_bytes(img)


def find_browser():
    env = os.environ.get("ES3C28P_BROWSER")
    if env:
        if Path(env).is_file():
            return env
        raise RuntimeError(f"ES3C28P_BROWSER is not a file: {env}")
    for name in ("msedge", "chrome", "chromium", "chromium-browser", "google-chrome", "brave-browser", "brave"):
        found = shutil.which(name)
        if found:
            return found
    candidates = [
        r"%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe",
        r"%ProgramFiles%\Microsoft\Edge\Application\msedge.exe",
        r"%ProgramFiles%\Google\Chrome\Application\chrome.exe",
        r"%ProgramFiles(x86)%\Google\Chrome\Application\chrome.exe",
        r"%LocalAppData%\Google\Chrome\Application\chrome.exe",
        r"%ProgramFiles%\BraveSoftware\Brave-Browser\Application\brave.exe",
        r"%LocalAppData%\BraveSoftware\Brave-Browser\Application\brave.exe",
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
        "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge",
    ]
    for candidate in candidates:
        path = os.path.expandvars(candidate)
        if Path(path).is_file():
            return path
    return None


def stop_process(proc):
    if not proc or proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except Exception:
        try:
            proc.kill()
            proc.wait(timeout=5)
        except Exception:
            pass


def start_server():
    if not (WWW / "es3c28p.html").is_file():
        raise RuntimeError("staged page missing: run tools/es3c28p-web/stage.ps1 first")
    port = free_port()
    proc = subprocess.Popen(
        [sys.executable, "serve.py", str(port)],
        cwd=str(WWW),
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    url = f"http://127.0.0.1:{port}/es3c28p.html"
    deadline = time.time() + 10
    try:
        while time.time() < deadline:
            if proc.poll() is not None:
                raise RuntimeError(f"local server stopped early with code {proc.returncode}")
            try:
                with urllib.request.urlopen(url, timeout=1) as response:
                    if response.status == 200:
                        return proc, url
            except Exception:
                time.sleep(0.1)
        raise RuntimeError("local server did not start")
    except Exception:
        stop_process(proc)
        raise


def start_browser(browser, url):
    port = free_port()
    profile = tempfile.mkdtemp(prefix="es3c28p-check-")
    args = [
        browser,
        "--headless=new",
        f"--remote-debugging-port={port}",
        f"--user-data-dir={profile}",
        "--no-first-run",
        "--no-default-browser-check",
        "--disable-extensions",
        "--disable-sync",
        "--disable-background-networking",
        "--mute-audio",
        "--window-size=1300,800",
        url,
    ]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    base = f"http://127.0.0.1:{port}"
    deadline = time.time() + 20
    try:
        while time.time() < deadline:
            if proc.poll() is not None:
                raise RuntimeError(f"browser exited early with code {proc.returncode}")
            try:
                with urllib.request.urlopen(base + "/json/list", timeout=1) as response:
                    targets = json.load(response)
                pages = [t for t in targets if t.get("type") == "page" and t.get("webSocketDebuggerUrl")]
                pages.sort(key=lambda t: not t.get("url", "").startswith("http://127.0.0.1"))
                if pages:
                    return proc, pages[0]["webSocketDebuggerUrl"], profile
            except Exception:
                pass
            time.sleep(0.15)
        raise RuntimeError("browser did not open a DevTools page")
    except Exception:
        stop_process(proc)
        shutil.rmtree(profile, ignore_errors=True)
        raise


def js_state(cdp):
    return evaluate(cdp, """(() => {
      const $ = (id) => document.getElementById(id);
      const c = $("screen");
      const r = c.getBoundingClientRect();
      const stageEl = $("stage");
      const stage = stageEl.getBoundingClientRect();
      const boardScrollEl = $("board-scroll");
      const header = document.querySelector("header");
      const pressed = (id) => $(id).getAttribute("aria-pressed");
      return {
        status: $("status").textContent,
        dot: $("status-dot").className,
        startLabel: $("start").textContent,
        startDisabled: $("start").disabled,
        runningClass: document.body.classList.contains("running"),
        stage: $("stage-readout").textContent,
        touch: $("touch-readout").textContent,
        headFits: header.scrollWidth <= header.clientWidth,
        headSize: [header.clientWidth, header.scrollWidth],
        boardScroll: [boardScrollEl.clientWidth, boardScrollEl.scrollWidth, boardScrollEl.scrollLeft],
        panel: $("panel-size").textContent,
        glass: [$("glass").offsetWidth, $("glass").offsetHeight],
        rect: [Math.round(r.width), Math.round(r.height)],
        inside: r.left >= 0 && r.right <= innerWidth && r.top >= 0 && r.bottom <= innerHeight
          && r.left >= stage.left && r.right <= stage.right && r.top >= stage.top && r.bottom <= stage.bottom,
        win: [innerWidth, innerHeight],
        zoom: $("device").style.getPropertyValue("--zoom"),
        pressed: {fit: pressed("zoom-fit"), "1x": pressed("zoom-1x"), "2x": pressed("zoom-2x")},
        rotate: $("rotate").textContent,
        landscape: $("device").classList.contains("landscape"),
        transform: getComputedStyle(c).transform,
        rendering: getComputedStyle(c).imageRendering,
      };
    })()""")


def js_log(cdp):
    return evaluate(cdp, """(() => {
      const $ = (id) => document.getElementById(id);
      const lines = [...document.querySelectorAll("#log > div")].map((x) => x.textContent);
      return {
        status: $("status").textContent,
        dot: $("status-dot").className,
        stage: $("stage-readout").textContent,
        touch: $("touch-readout").textContent,
        count: lines.length,
        lines,
        last: lines[lines.length - 1] || "",
        sdNote: $("sd-note").textContent,
      };
    })()""")


def png_size(record):
    b = record["bytes"]
    return ((b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19],
            (b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23])


def get_download(cdp, before):
    wait_for(cdp, f"window.__checkDownloads && window.__checkDownloads.length > {before}", "download")
    return evaluate(cdp, f"window.__checkDownloads[{before}].result")


def run_checks(cdp, card_path):
    results = []

    def check(name, func):
        try:
            func()
        except Exception as exc:
            results.append((name, str(exc)))
            print(f"FAIL  {name}: {exc}")
        else:
            results.append((name, ""))
            print(f"PASS  {name}")

    def click(element_id):
        evaluate(cdp, f"document.getElementById('{element_id}').click()")

    def require(condition, message):
        if not condition:
            raise AssertionError(message)

    def wait_state(predicate, label, timeout=5):
        end = time.time() + timeout
        state = None
        while time.time() < end:
            state = js_state(cdp)
            if predicate(state):
                return state
            time.sleep(0.08)
        raise AssertionError(f"timeout waiting for {label}: {state}")

    def wait_ready(timeout=25):
        wait_for(cdp, """(() => {
          const $ = (id) => document.getElementById(id);
          const lines = [...document.querySelectorAll("#log > div")].map((x) => x.textContent);
          return $("status").textContent === "running" && lines.includes("STAGE: ready")
            && $("display-note").textContent === "Ready." && $("touch-note").textContent === "Ready.";
        })()""", "firmware ready", timeout)

    def wait_reset(before, timeout=25):
        wait_for(cdp, f"""(() => {{
          const $ = (id) => document.getElementById(id);
          const lines = [...document.querySelectorAll("#log > div")].map((x) => x.textContent);
          const fresh = lines.slice({before});
          return $("status").textContent === "running" && fresh.includes("chip reset")
            && fresh.some((x) => x.startsWith("SD: mounted"))
            && fresh.some((x) => x.startsWith("SD: file"))
            && fresh.includes("STAGE: ready")
            && $("display-note").textContent === "Ready."
            && $("touch-note").textContent === "Ready.";
        }})()""", "reset boot and SD mount", timeout)
        log = js_log(cdp)
        return log["lines"][before:], log

    def require_card_mount(fresh, log, label, name):
        require("SD: mounted 4 MiB" in fresh,
                f"{label} SD size lines are {[x for x in fresh if x.startswith('SD:')]}")
        require(any("hello.txt" in x.lower() for x in fresh if x.startswith("SD: file")),
                f"{label} SD file line missing: {fresh}")
        require(f"Mounted: yes · {name}" in log["sdNote"] and "hello.txt" in log["sdNote"].lower(),
                f"{label} storage note is {log['sdNote']}")
        require(not any("already has an SD card" in x for x in fresh),
                f"{label} reported an already-attached SD card")

    def page_loaded():
        wait_for(cdp, '''document.readyState === "complete"
          && !!document.getElementById("start").onclick
          && document.getElementById("status").textContent === "idle"''', "page load", 15)
        state = js_state(cdp)
        cards = evaluate(cdp, """(() => ({
          count: document.querySelectorAll(".card").length,
          missing: ["zoom-fit", "zoom-1x", "zoom-2x", "rotate", "screen", "restart-ready",
                    "stage-readout", "touch-readout", "sd-test"].filter((id) => !document.getElementById(id)),
          restartReadyDisabled: document.getElementById("restart-ready").disabled,
          testCardDisabled: document.getElementById("sd-test").disabled,
        }))()""")
        require(not cards["missing"], f"missing elements: {cards['missing']}")
        require(cards["count"] == 6, f"expected 6 cards, found {cards['count']}")
        require(cards["restartReadyDisabled"], "Restart + ready starts enabled")
        require(cards["testCardDisabled"], "Create test card starts enabled")
        require(state["stage"] == "-" and state["touch"] == "-", f"initial readouts are {state['stage']} / {state['touch']}")
        require(state["headFits"], "top bar overflows at 1300 px")
        require(state["panel"] == "240 × 320", f"panel pill is {state['panel']}")
        require(state["rect"] == [240, 320], f"1x canvas is {state['rect']}")
        require(state["pressed"] == {"fit": "false", "1x": "true", "2x": "false"},
                f"default pressed state is {state['pressed']}")

    def start_runs():
        # Install a download capture after load so the browser does not save files.
        evaluate(cdp, """(() => {
          window.__checkDownloads = [];
          HTMLAnchorElement.prototype.click = function () {
            const rec = { name: this.download };
            rec.result = fetch(this.href).then((r) => r.blob()).then(async (b) => {
              const u = new Uint8Array(await b.slice(0, 32).arrayBuffer());
              return { name: rec.name, type: b.type, size: b.size, bytes: Array.from(u) };
            });
            window.__checkDownloads.push(rec);
          };
        })()""")
        click("start")
        wait_ready()
        state = js_state(cdp)
        stats = evaluate(cdp, """(() => {
          const c = document.getElementById("screen");
          const d = c.getContext("2d").getImageData(0, 0, c.width, c.height).data;
          let nonblack = 0;
          const colors = new Set();
          for (let i = 0; i < d.length; i += 4) {
            if (d[i] || d[i + 1] || d[i + 2]) nonblack++;
            colors.add((d[i] << 16) | (d[i + 1] << 8) | d[i + 2]);
          }
          return {
            nonblack, colors: colors.size,
            details: [...document.querySelectorAll(".card .details")].filter((x) => getComputedStyle(x).display !== "none").length,
            empty: [...document.querySelectorAll(".card .empty")].filter((x) => getComputedStyle(x).display !== "none").length,
            screens: [...document.querySelectorAll("#log > div")].filter((x) => x.textContent.startsWith("SCREEN:")).length,
          };
        })()""")
        require(state["status"] == "running", f"status is {state['status']}")
        require(state["dot"] == "dot ok", f"status dot is {state['dot']}")
        require(state["stage"] == "ready", f"stage pill is {state['stage']}")
        require(state["touch"] == "-", f"touch point pill is {state['touch']}")
        require(not evaluate(cdp, "document.getElementById('restart-ready').disabled"), "Restart + ready stayed disabled")
        require(not evaluate(cdp, "document.getElementById('sd-test').disabled"), "Create test card stayed disabled")
        require(stats["details"] == 6 and stats["empty"] == 0, f"cards not filled: {stats}")
        require(stats["nonblack"] > 1000 and stats["colors"] > 10, f"LCD is blank: {stats}")
        require(stats["screens"] > 0, "no SCREEN: line in the log")

    def zoom_portrait():
        click("zoom-2x")
        state = wait_state(lambda s: s["rect"] == [480, 640], "2x zoom")
        require(state["pressed"]["2x"] == "true" and state["pressed"]["1x"] == "false",
                f"2x pressed state is {state['pressed']}")
        require(state["rendering"] == "pixelated", f"rendering is {state['rendering']}")
        click("zoom-1x")
        wait_state(lambda s: s["rect"] == [240, 320], "1x zoom")
        click("zoom-fit")
        fit = wait_state(lambda s: s["pressed"]["fit"] == "true" and s["inside"], "Fit")
        require(abs(fit["rect"][0] / fit["rect"][1] - 0.75) < 0.01, f"Fit aspect is {fit['rect']}")
        cdp.call("Emulation.setDeviceMetricsOverride", {"width": 900, "height": 700, "deviceScaleFactor": 1, "mobile": False})
        small = wait_state(lambda s: s["win"] == [900, 700] and s["rect"] != fit["rect"] and s["inside"], "Fit resize")
        require(small["headFits"], "top bar overflows at 900 px")
        cdp.call("Emulation.setDeviceMetricsOverride", {"width": 1300, "height": 800, "deviceScaleFactor": 1, "mobile": False})
        wait_state(lambda s: s["win"] == [1300, 800] and s["inside"], "restored Fit")
        click("zoom-1x")
        wait_state(lambda s: s["rect"] == [240, 320], "1x zoom after Fit")

    def landscape_zoom():
        click("rotate")
        state = wait_state(lambda s: s["landscape"] and s["rotate"] == "Back to portrait", "landscape")
        require(state["panel"] == "320 × 240", f"landscape panel is {state['panel']}")
        require(state["rect"] == [320, 240], f"landscape 1x is {state['rect']}")
        require(state["transform"] == "matrix(0, -1, 1, 0, 0, 0)", f"transform is {state['transform']}")
        click("zoom-2x")
        wait_state(lambda s: s["rect"] == [640, 480], "landscape 2x")
        click("zoom-1x")
        wait_state(lambda s: s["rect"] == [320, 240], "landscape 1x")
        before = js_log(cdp)["count"]
        evaluate(cdp, """(async () => {
          const c = document.getElementById("screen");
          const r = c.getBoundingClientRect();
          const orig = HTMLCanvasElement.prototype.setPointerCapture;
          HTMLCanvasElement.prototype.setPointerCapture = () => {};
          const mk = (type, x, y) => new PointerEvent(type, {
            pointerId: 7, pointerType: "mouse", isPrimary: true, button: 0,
            buttons: type === "pointerup" ? 0 : 1, clientX: x, clientY: y, bubbles: true, cancelable: true,
          });
          c.dispatchEvent(mk("pointerdown", r.left + 0.5, r.top + 0.5));
          await new Promise((resolve) => setTimeout(resolve, 80));
          c.dispatchEvent(mk("pointerup", r.left + 0.5, r.top + 0.5));
          HTMLCanvasElement.prototype.setPointerCapture = orig;
        })()""")
        wait_for(cdp, f"""(() => {{
          const fresh = [...document.querySelectorAll("#log > div")].slice({before}).map((x) => x.textContent);
          return fresh.includes("TOUCH: x=239 y=0") && fresh.includes("TOUCH: released");
        }})()""", "landscape touch", 5)
        require(js_state(cdp)["touch"] == "239,0", f"touch point pill is {js_state(cdp)['touch']}")
        evaluate(cdp, "document.getElementById('screen').dispatchEvent(new PointerEvent('pointerleave'))")
        require(js_state(cdp)["touch"] == "-", f"touch point pill after leave is {js_state(cdp)['touch']}")
        click("rotate")
        wait_state(lambda s: not s["landscape"] and s["rect"] == [240, 320], "portrait again")

    def narrow_scroll():
        def screen_edges():
            return evaluate(cdp, """(() => {
              const box = document.getElementById("board-scroll");
              const screen = document.getElementById("screen");
              const br = box.getBoundingClientRect();
              box.scrollLeft = 0;
              const leftOk = screen.getBoundingClientRect().left >= br.left - 1;
              box.scrollLeft = box.scrollWidth;
              const rightOk = screen.getBoundingClientRect().right <= br.right + 1;
              box.scrollLeft = 0;
              return {leftOk, rightOk};
            })()""")

        def controls_fit():
            return evaluate(cdp, """(() => {
              const stage = document.getElementById("stage").getBoundingClientRect();
              const fits = (id) => {
                const r = document.getElementById(id).getBoundingClientRect();
                return r.left >= stage.left && r.right <= stage.right && r.left >= 0 && r.right <= innerWidth;
              };
              return {under: fits("under"), hint: fits("hint")};
            })()""")

        cdp.call("Emulation.setDeviceMetricsOverride", {"width": 446, "height": 700, "deviceScaleFactor": 1, "mobile": False})
        state = wait_state(lambda s: s["win"] == [446, 700], "446 px window")
        require(state["headFits"], f"top bar overflows at 446 px: {state['headSize']}")
        click("zoom-2x")
        state = wait_state(lambda s: s["rect"] == [480, 640], "narrow 2x zoom")
        require(state["boardScroll"][1] > state["boardScroll"][0],
                f"2x has no horizontal scroll at 446 px: {state['boardScroll']}")
        edges = screen_edges()
        require(edges["leftOk"] and edges["rightOk"], f"2x screen is clipped at 446 px: {edges}")
        controls = controls_fit()
        require(controls["under"] and controls["hint"], f"2x controls are clipped at 446 px: {controls}")
        click("zoom-1x")
        wait_state(lambda s: s["rect"] == [240, 320], "narrow 1x zoom")
        click("rotate")
        wait_state(lambda s: s["landscape"] and s["rect"] == [320, 240], "narrow landscape")
        click("zoom-2x")
        state = wait_state(lambda s: s["rect"] == [640, 480], "narrow landscape 2x")
        require(state["boardScroll"][1] > state["boardScroll"][0],
                f"landscape 2x has no horizontal scroll at 446 px: {state['boardScroll']}")
        edges = screen_edges()
        require(edges["leftOk"] and edges["rightOk"], f"landscape 2x screen is clipped at 446 px: {edges}")
        controls = controls_fit()
        require(controls["under"] and controls["hint"], f"landscape 2x controls are clipped at 446 px: {controls}")
        click("zoom-fit")
        fit = wait_state(lambda s: s["pressed"]["fit"] == "true" and s["inside"]
                         and s["rect"][0] > 0 and s["rect"][1] > 0, "narrow Fit")
        require(fit["rect"][0] < 640 and fit["rect"][1] < 480,
                f"narrow Fit did not scale down landscape 2x: {fit['rect']}")
        require(abs(fit["rect"][0] / fit["rect"][1] - 4 / 3) < 0.01,
                f"narrow Fit aspect is {fit['rect']}")
        require(fit["boardScroll"][1] <= fit["boardScroll"][0], f"Fit still scrolls at 446 px: {fit['boardScroll']}")
        click("zoom-1x")
        click("rotate")
        wait_state(lambda s: not s["landscape"] and s["rect"] == [240, 320], "portrait after narrow check")
        cdp.call("Emulation.setDeviceMetricsOverride", {"width": 1300, "height": 800, "deviceScaleFactor": 1, "mobile": False})
        wait_state(lambda s: s["win"] == [1300, 800], "restore 1300 px window")

    def touch_center():
        before = js_log(cdp)["count"]
        click("tap-center")
        wait_for(cdp, f"""(() => {{
          const fresh = [...document.querySelectorAll("#log > div")].slice({before}).map((x) => x.textContent);
          return fresh.includes("TOUCH: x=120 y=160") && fresh.includes("TOUCH: released");
        }})()""", "center touch", 3)
        require(js_log(cdp)["touch"] == "120,160", f"touch point pill is {js_log(cdp)['touch']}")

    def keyboard_touch():
        require(evaluate(cdp, "document.getElementById('screen').tabIndex === 0"),
                "touch canvas is not focusable")
        evaluate(cdp, "document.getElementById('screen').dispatchEvent(new PointerEvent('pointerleave'))")
        require(js_state(cdp)["touch"] == "-", f"touch pill before keyboard focus is {js_state(cdp)['touch']}")
        require(evaluate(cdp, "document.getElementById('screen').focus(); document.activeElement.id === 'screen'"),
                "touch canvas did not take focus")
        require(js_state(cdp)["touch"] == "-", f"focus changed the touch pill to {js_state(cdp)['touch']}")
        evaluate(cdp, """(() => {
          const c = document.getElementById("screen");
          const key = (name) => c.dispatchEvent(new KeyboardEvent("keydown", {key: name, bubbles: true, cancelable: true}));
          key("ArrowRight");
          key("ArrowDown");
        })()""")
        require(js_state(cdp)["touch"] == "128,168", f"arrow keys gave {js_state(cdp)['touch']}")
        before = js_log(cdp)["count"]
        evaluate(cdp, "document.getElementById('screen').dispatchEvent(new KeyboardEvent('keydown', {key: ' ', bubbles: true, cancelable: true}))")
        wait_for(cdp, f"""(() => {{
          const fresh = [...document.querySelectorAll("#log > div")].slice({before}).map((x) => x.textContent);
          return fresh.includes("TOUCH: x=128 y=168") && fresh.includes("TOUCH: released");
        }})()""", "keyboard tap", 3)
        click("rotate")
        wait_state(lambda s: s["landscape"] and s["rect"] == [320, 240], "keyboard landscape")
        evaluate(cdp, "document.getElementById('screen').dispatchEvent(new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true, cancelable: true}))")
        require(js_state(cdp)["touch"] == "136,168", f"landscape arrow gave {js_state(cdp)['touch']}")
        before = js_log(cdp)["count"]
        evaluate(cdp, "document.getElementById('screen').dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter', bubbles: true, cancelable: true}))")
        wait_for(cdp, f"""(() => {{
          const fresh = [...document.querySelectorAll("#log > div")].slice({before}).map((x) => x.textContent);
          return fresh.includes("TOUCH: x=136 y=168") && fresh.includes("TOUCH: released");
        }})()""", "keyboard Enter tap", 3)
        click("rotate")
        wait_state(lambda s: not s["landscape"] and s["rect"] == [240, 320], "keyboard portrait")
        evaluate(cdp, """(() => {
          const c = document.getElementById("screen");
          const key = (name) => c.dispatchEvent(new KeyboardEvent("keydown", {key: name, bubbles: true, cancelable: true}));
          for (let i = 0; i < 40; i++) { key("ArrowLeft"); key("ArrowUp"); }
        })()""")
        require(js_state(cdp)["touch"] == "0,0", f"arrow keys did not clamp at 0,0: {js_state(cdp)['touch']}")
        evaluate(cdp, "document.getElementById('screen').dispatchEvent(new KeyboardEvent('keydown', {key: 'ArrowLeft', bubbles: true, cancelable: true}))")
        require(js_state(cdp)["touch"] == "0,0", f"arrow keys moved past 0,0: {js_state(cdp)['touch']}")

    def battery_preset():
        click("battery-wifi")
        wait_for(cdp, "document.getElementById('battery-val').textContent === 'Battery: 3647 mV'", "Wi-Fi battery readback", 6)
        values = evaluate(cdp, """(() => {
          const $ = (id) => document.getElementById(id).textContent;
          return {load: $("battery-load-val"), adc: $("adc-val"), drop: $("drop-val")};
        })()""")
        require(values == {"load": "355 mA", "adc": "ADC: 1824 mV", "drop": "Drop: 53 mV"}, f"battery readback is {values}")

    def console_controls():
        click("pause-log")
        require(evaluate(cdp, "document.getElementById('pause-log').textContent") == "Resume log", "pause did not rename the button")
        held = js_log(cdp)["count"]
        time.sleep(2.3)
        require(js_log(cdp)["count"] == held, "paused log accepted new lines")
        click("pause-log")
        wait_for(cdp, f"[...document.querySelectorAll('#log > div')].length > {held}", "resumed log", 3)
        click("wrap-log")
        require(evaluate(cdp, "document.getElementById('log').classList.contains('nowrap')"), "Wrap did not turn on nowrap")
        click("wrap-log")
        require(not evaluate(cdp, "document.getElementById('log').classList.contains('nowrap')"), "Wrap did not turn off nowrap")
        click("clear-log")
        require(js_log(cdp)["count"] == 0, "Clear did not empty the log")

    def save_png():
        before = evaluate(cdp, "window.__checkDownloads.length")
        click("zoom-2x")
        wait_state(lambda s: s["rect"] == [480, 640], "portrait 2x before PNG save")
        click("save-png")
        record = get_download(cdp, before)
        require(bytes(record["bytes"][:8]) == b"\x89PNG\r\n\x1a\n", "portrait file is not a PNG")
        require(record["type"] == "image/png", f"portrait PNG type is {record['type']}")
        require(png_size(record) == (240, 320), f"portrait PNG is {png_size(record)}")
        require(bool(re.match(r"^es3c28p-screen-\d{8}-\d{6}\.png$", record["name"])), f"portrait PNG name is {record['name']}")
        click("zoom-1x")
        wait_state(lambda s: s["rect"] == [240, 320], "1x before rotated PNG")
        click("rotate")
        wait_state(lambda s: s["landscape"], "landscape before PNG save")
        click("zoom-2x")
        wait_state(lambda s: s["rect"] == [640, 480], "landscape 2x before PNG save")
        before = evaluate(cdp, "window.__checkDownloads.length")
        click("save-png")
        record = get_download(cdp, before)
        require(bytes(record["bytes"][:8]) == b"\x89PNG\r\n\x1a\n", "landscape file is not a PNG")
        require(png_size(record) == (320, 240), f"landscape PNG is {png_size(record)}")
        click("zoom-1x")
        wait_state(lambda s: s["rect"] == [320, 240], "landscape 1x after PNG save")
        click("rotate")
        wait_state(lambda s: not s["landscape"] and s["rect"] == [240, 320], "portrait after PNG save")

    def pick_card():
        cdp.call("DOM.enable")
        doc = cdp.call("DOM.getDocument", {"depth": 0})
        node = cdp.call("DOM.querySelector", {"nodeId": doc["root"]["nodeId"], "selector": "#sd-file"})
        cdp.call("DOM.setFileInputFiles", {"files": [str(card_path)], "nodeId": node["nodeId"]})
        try:
            # Chromium may set files without sending a change event.
            wait_for(cdp, """document.getElementById('sd-note').textContent.includes('picked')""", "card pick", 1.5)
        except AssertionError:
            evaluate(cdp, "document.getElementById('sd-file').dispatchEvent(new Event('change', {bubbles: true}))")
            wait_for(cdp, """document.getElementById('sd-note').textContent.includes('picked')""", "card pick", 3)
        note = evaluate(cdp, "document.getElementById('sd-note').textContent")
        require("Selected: card.img (not mounted)" in note and "Mounted: yes · test-card.img" in note,
                f"pick note is {note}")
        require(evaluate(cdp, "document.getElementById('sd-save').disabled"),
                "Save card image stayed on for a pending replacement")

    def first_reset():
        before = js_log(cdp)["count"]
        click("restart")
        fresh, log = wait_reset(before)
        require_card_mount(fresh, log, "first reset", "card.img")
        require(not evaluate(cdp, "document.getElementById('sd-save').disabled"),
                "Save card image stayed off after Reset chip")

    def test_card():
        click("sd-test")
        wait_for(cdp, "document.getElementById('sd-note').textContent.includes('Test card created')", "test card create", 3)
        note = evaluate(cdp, "document.getElementById('sd-note').textContent")
        require("Mounted: no" in note and "Selected: test-card.img (not mounted)" in note,
                f"test card note is {note}")
        require(evaluate(cdp, "document.getElementById('sd-save').disabled"),
                "Save card image turned on before the test card mounted")
        before = js_log(cdp)["count"]
        click("restart")
        fresh, log = wait_reset(before)
        require_card_mount(fresh, log, "test card", "test-card.img")
        require(not evaluate(cdp, "document.getElementById('sd-save').disabled"),
                "Save card image stayed off after mounting the test card")
        before_dl = evaluate(cdp, "window.__checkDownloads.length")
        click("sd-save")
        record = get_download(cdp, before_dl)
        require(record["name"] == "es3c28p-card.img" and record["type"] == "application/octet-stream",
                f"test card download is {record['name']} / {record['type']}")
        require(record["size"] == 4 * 1024 * 1024, f"test card download size is {record['size']}")
        require(bytes(record["bytes"][3:11]) == b"MSDOS5.0", f"test card boot sector is {record['bytes'][:16]}")

    def card_mount():
        pick_card()
        first_reset()

    def bad_card():
        def bad_pick(script, text):
            evaluate(cdp, script)
            wait_for(cdp, f"document.getElementById('sd-note').textContent.includes('{text}')", "bad card pick", 3)
            note = evaluate(cdp, "document.getElementById('sd-note').textContent")
            require("Mounted: yes · card.img" in note, f"bad pick changed the mounted card: {note}")
            require(not evaluate(cdp, "document.getElementById('sd-save').disabled"),
                    "Save card image turned off after a bad pick")

        bad_pick("""(() => {
          const input = document.getElementById("sd-file");
          const dt = new DataTransfer();
          dt.items.add(new File([new Uint8Array(600)], "bad.img"));
          input.files = dt.files;
          input.dispatchEvent(new Event("change", {bubbles: true}));
        })()""", "looks invalid")
        bad_pick("""(() => {
          const bytes = new Uint8Array(512);
          bytes[510] = 0x55;
          bytes[511] = 0xaa;
          const input = document.getElementById("sd-file");
          const dt = new DataTransfer();
          dt.items.add(new File([bytes], "bad-sector.img"));
          input.files = dt.files;
          input.dispatchEvent(new Event("change", {bubbles: true}));
        })()""", "invalid sector size 0")

    def repeated_reset():
        before = js_log(cdp)["count"]
        click("restart")
        fresh, log = wait_reset(before)
        require(log["dot"] == "dot ok", f"status dot after second reset is {log['dot']}")
        require_card_mount(fresh, log, "second reset", "card.img")
        before_dl = evaluate(cdp, "window.__checkDownloads.length")
        click("sd-save")
        record = get_download(cdp, before_dl)
        require(record["name"] == "es3c28p-card.img" and record["type"] == "application/octet-stream", f"card download is {record['name']} / {record['type']}")
        require(record["size"] == 4 * 1024 * 1024, f"card download size is {record['size']}")

    def restart_ready():
        before = js_log(cdp)["count"]
        click("restart-ready")
        fresh, log = wait_reset(before)
        require("restart + ready: waiting for STAGE: ready" in fresh,
                f"waiting line missing: {fresh}")
        require("restart + ready: STAGE: ready" in fresh,
                f"ready line missing: {fresh}")
        require(not any("timed out" in x for x in fresh), f"Restart + ready timed out: {fresh}")
        require(log["stage"] == "ready", f"stage pill after Restart + ready is {log['stage']}")
        require(log["dot"] == "dot ok", f"status dot after Restart + ready is {log['dot']}")
        require_card_mount(fresh, log, "restart + ready", "card.img")

    def stop_restart():
        state = js_state(cdp)
        require(state["startLabel"] == "Stop" and not state["startDisabled"],
                f"Start button while running is {state['startLabel']} / disabled {state['startDisabled']}")
        evaluate(cdp, """(() => {
          window.__errs = [];
          window.addEventListener("error", (e) => window.__errs.push(String(e.message)));
        })()""")
        # A tap and a battery change start short timers: Stop must cancel them.
        click("tap-center")
        evaluate(cdp, """(() => {
          const r = document.getElementById("battery-rest");
          r.value = "3600";
          r.dispatchEvent(new Event("input", {bubbles: true}));
        })()""")
        click("start")
        stopped = wait_state(lambda s: s["status"] == "idle" and not s["runningClass"]
                             and s["startLabel"] == "Start", "stopped state")
        time.sleep(0.4)
        errs = evaluate(cdp, "window.__errs")
        require(errs == [], f"errors after Stop with pending timers: {errs}")
        require(stopped["dot"] == "dot", f"stopped dot is {stopped['dot']}")
        require(stopped["stage"] == "-" and stopped["touch"] == "-",
                f"stopped readouts are {stopped['stage']} / {stopped['touch']}")
        require(not stopped["startDisabled"], "Start stayed disabled after Stop")
        rest = evaluate(cdp, """(() => {
          const $ = (id) => document.getElementById(id);
          const ids = ["restart", "restart-ready", "tap-center", "battery-36", "listen", "sd-pick",
                       "sd-test", "sd-save", "save-png", "mic-mute", "battery-rest", "battery-idle",
                       "battery-wifi", "battery-load", "battery-res"];
          const c = $("screen");
          const d = c.getContext("2d").getImageData(0, 0, c.width, c.height).data;
          let nonblack = 0;
          for (let i = 0; i < d.length; i += 4) if (d[i] || d[i + 1] || d[i + 2]) nonblack++;
          return {
            enabled: ids.filter((id) => !$(id).disabled),
            empty: [...document.querySelectorAll(".card .empty")].filter((x) => getComputedStyle(x).display !== "none").length,
            details: [...document.querySelectorAll(".card .details")].filter((x) => getComputedStyle(x).display !== "none").length,
            nonblack,
            fps: $("fps").textContent,
            sdNote: $("sd-note").textContent,
            displayNote: $("display-note").textContent,
            touchNote: $("touch-note").textContent,
            stageNote: $("stage-readout").textContent,
            restVal: $("rest-val").textContent,
          };
        })()""")
        require(rest["enabled"] == [], f"controls still enabled after Stop: {rest['enabled']}")
        require(rest["empty"] == 3 and rest["details"] == 0, f"cards after Stop: {rest}")
        require(rest["displayNote"] == "Press Start to run the demo." and rest["touchNote"] == "Press Start to run the demo.",
                f"display/touch notes after Stop are {rest['displayNote']} / {rest['touchNote']}")
        require(rest["nonblack"] == 0, f"screen kept pixels after Stop: {rest['nonblack']}")
        require(rest["fps"] == "–", f"fps after Stop is {rest['fps']}")
        require(rest["stageNote"] == "-", f"stage pill after Stop is {rest['stageNote']}")
        require(rest["sdNote"].startswith("No card."), f"storage note after Stop is {rest['sdNote']}")
        require(rest["restVal"] == "Rest: 3.70 V (3700 mV)", f"rest readout after Stop is {rest['restVal']}")
        log = js_log(cdp)
        require(log["last"] == "stopped", f"last log line after Stop is {log['last']!r}")
        before = log["count"]
        click("start")
        wait_for(cdp, f"""(() => {{
          const $ = (id) => document.getElementById(id);
          const fresh = [...document.querySelectorAll("#log > div")].slice({before}).map((x) => x.textContent);
          if ($("status").textContent !== "running" || !fresh.includes("STAGE: ready")) return false;
          const c = $("screen");
          const d = c.getContext("2d").getImageData(0, 0, c.width, c.height).data;
          let n = 0;
          for (let i = 0; i < d.length; i += 4) if (d[i] || d[i + 1] || d[i + 2]) n++;
          return n > 1000;
        }})()""", "second Start LCD", 25)
        again = js_state(cdp)
        require(again["status"] == "running" and again["dot"] == "dot ok", f"second Start state is {again['status']}")
        require(again["startLabel"] == "Stop" and not again["startDisabled"],
                f"Start button after second Start is {again['startLabel']} / disabled {again['startDisabled']}")
        require(again["stage"] == "ready", f"stage pill after second Start is {again['stage']}")
        # Stop a second time: the cleanup must work on every cycle.
        click("start")
        final = wait_state(lambda s: s["status"] == "idle" and not s["runningClass"]
                           and s["startLabel"] == "Start", "second stop")
        require(final["dot"] == "dot", f"second Stop dot is {final['dot']}")
        require(js_log(cdp)["last"] == "stopped", "second Stop did not log stopped")
        time.sleep(0.4)
        errs = evaluate(cdp, "window.__errs")
        require(errs == [], f"errors after second Stop: {errs}")

    check("page loaded with default 1x zoom", page_loaded)
    check("Start runs the firmware and draws the LCD", start_runs)
    check("zoom 2x, 1x, Fit, and window resize", zoom_portrait)
    check("landscape rotation, zoom, and top-left tap", landscape_zoom)
    check("narrow window scrolls 2x and landscape views", narrow_scroll)
    check("Tap center sends touch", touch_center)
    check("Keyboard focus and arrow keys place touch", keyboard_touch)
    check("Battery Wi-Fi TX preset updates readback", battery_preset)
    check("Console pause, wrap, and clear", console_controls)
    check("Save screen PNG keeps panel size", save_png)
    check("Create test card mounts and saves a 4 MiB card", test_card)
    check("Card pick and first Reset chip mount the card", card_mount)
    check("Bad card image is rejected at pick time", bad_card)
    check("Second Reset chip keeps the card mounted", repeated_reset)
    check("Restart + ready quick action waits for STAGE: ready", restart_ready)
    check("Stop returns to idle and Start runs again", stop_restart)

    passed = sum(1 for _, err in results if not err)
    failed = len(results) - passed
    print(f"\nResult: {passed} passed, {failed} failed")
    return failed == 0


def main():
    server = browser = profile = None
    card_dir = tempfile.mkdtemp(prefix="es3c28p-card-")
    try:
        browser_path = find_browser()
        if not browser_path:
            raise RuntimeError("no browser found: install Edge, Chrome, or Brave, or set ES3C28P_BROWSER")
        card_path = Path(card_dir) / "card.img"
        make_test_card(card_path)
        server, url = start_server()
        browser, ws_url, profile = start_browser(browser_path, url)
        cdp = WebSocket(ws_url)
        cdp.call("Emulation.setDeviceMetricsOverride", {"width": 1300, "height": 800, "deviceScaleFactor": 1, "mobile": False})
        ok = run_checks(cdp, card_path)
        return 0 if ok else 1
    except Exception as exc:
        print(f"FAIL  setup: {exc}")
        return 1
    finally:
        stop_process(browser)
        stop_process(server)
        if profile:
            shutil.rmtree(profile, ignore_errors=True)
        shutil.rmtree(card_dir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
