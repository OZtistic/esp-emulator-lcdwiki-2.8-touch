#!/usr/bin/env python3
"""One-command local start for the ES3C28P web app.

Stage the page when needed, start serve.py on 127.0.0.1, open the page in
the default browser, and stop the server when you press Ctrl+C.
"""

import argparse
import os
import shutil
import signal
import socket
import subprocess
import sys
import time
import urllib.request
import webbrowser
from pathlib import Path

WEB_DIR = Path(__file__).resolve().parent
WWW = WEB_DIR / "www"
FORK_ROOT = WEB_DIR.parent.parent
PARTS = ("ili9341", "ft6336g", "es8311", "ws2812", "battery")

STAGED_FILES = (
    "index.html",
    "es3c28p.html",
    "es3c28p.js",
    "es3c28p.css",
    "serve.py",
    "board.json",
    "lcdwiki_es3c28p_demo.bin",
    "pkg/esp_emu.js",
    "pkg/esp_emu_bg.wasm",
    "pkg/LICENSE",
    "cosim.js",
    "part-worker.js",
    "vendor/esp_cosim_pb.js",
    *(f"{name}.wasm" for name in PARTS),
)

COPIES = (
    (WEB_DIR / "index.html", WWW / "index.html"),
    (WEB_DIR / "es3c28p.html", WWW / "es3c28p.html"),
    (WEB_DIR / "es3c28p.js", WWW / "es3c28p.js"),
    (WEB_DIR / "es3c28p.css", WWW / "es3c28p.css"),
    (WEB_DIR / "serve.py", WWW / "serve.py"),
    (FORK_ROOT / "examples/boards/lcdwiki_es3c28p/board.json", WWW / "board.json"),
    (
        FORK_ROOT / "firmware/lcdwiki_es3c28p_demo/lcdwiki_es3c28p_demo.bin",
        WWW / "lcdwiki_es3c28p_demo.bin",
    ),
    *(
        (
            FORK_ROOT / f"examples/parts/{name}/target/wasm32-unknown-unknown/release/{name}.wasm",
            WWW / f"{name}.wasm",
        )
        for name in PARTS
    ),
)


def needs_staging():
    if not all((WWW / name).is_file() for name in STAGED_FILES):
        return True
    for source, staged in COPIES:
        if source.is_file() and source.stat().st_mtime > staged.stat().st_mtime:
            return True
    return False


def stage():
    script = WEB_DIR / "stage.ps1"
    if os.name == "nt":
        shell = shutil.which("powershell.exe") or "powershell.exe"
        command = [shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script)]
    else:
        shell = shutil.which("pwsh")
        if not shell:
            raise RuntimeError("stage.ps1 needs PowerShell. Run it once before start.py.")
        command = [shell, "-NoProfile", "-File", str(script)]
    print("Staging the web app...", flush=True)
    if subprocess.run(command).returncode != 0:
        raise RuntimeError("staging failed")


def free_port(preferred):
    last = min(preferred + 49, 65535)
    for port in range(preferred, last + 1):
        with socket.socket() as sock:
            try:
                sock.bind(("127.0.0.1", port))
                return port
            except OSError:
                continue
    raise RuntimeError(f"no free port from {preferred} to {last}")


def wait_for_server(server, url, timeout=20):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if server.poll() is not None:
            raise RuntimeError(f"serve.py stopped early with code {server.returncode}")
        try:
            with urllib.request.urlopen(url, timeout=1) as response:
                if response.status == 200:
                    return
        except Exception:
            time.sleep(0.15)
    raise RuntimeError(f"the server did not answer at {url}")


def stop_server(server):
    if server is None or server.poll() is not None:
        return
    try:
        server.terminate()
        server.wait(timeout=5)
    except Exception:
        try:
            server.kill()
            server.wait(timeout=5)
        except Exception:
            pass


def stop_signal(signum, frame):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser(description="Start the ES3C28P web app locally.")
    parser.add_argument("--port", type=int, default=8080, help="first port to try (default 8080)")
    parser.add_argument("--no-browser", action="store_true", help="print the URL without opening a browser")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")

    for name in ("SIGINT", "SIGTERM", "SIGBREAK"):
        sig = getattr(signal, name, None)
        if sig is not None:
            try:
                signal.signal(sig, stop_signal)
            except (ValueError, OSError):
                pass

    server = None
    try:
        if needs_staging():
            stage()
        if not (WWW / "es3c28p.html").is_file():
            raise RuntimeError("staged page is missing after staging")
        port = free_port(args.port)
        url = f"http://127.0.0.1:{port}/es3c28p.html"
        server = subprocess.Popen(
            [sys.executable, "serve.py", str(port)],
            cwd=str(WWW),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        wait_for_server(server, url)
        print(f"Serving {WWW}", flush=True)
        print(f"URL: {url}", flush=True)
        if not args.no_browser:
            try:
                opened = webbrowser.open(url)
            except Exception:
                opened = False
            if opened:
                print("Opened in the default browser.", flush=True)
            else:
                print("Could not open a browser. Open the URL above.", flush=True)
        print("Press Ctrl+C to stop.", flush=True)
        while True:
            if server.poll() is not None:
                raise RuntimeError(f"serve.py stopped early with code {server.returncode}")
            time.sleep(0.3)
    except KeyboardInterrupt:
        if server is not None:
            print("\nStopping the local server.", flush=True)
        return 0
    except Exception as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1
    finally:
        stop_server(server)


if __name__ == "__main__":
    sys.exit(main())
