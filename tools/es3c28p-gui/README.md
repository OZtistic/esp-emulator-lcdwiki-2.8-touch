# ES3C28P desktop wrapper (M1 core)

A Qt 6 Windows app that shows the emulated ES3C28P LCD from the WSL
emulator. It turns mouse input into touch, shows the firmware UART log,
and controls the emulator process, chip reset, and EN (chip reset pin).

This is milestone M0 and M1 only. Peripheral panels (battery, SD card, LED,
audio, Wi-Fi, BT) come in M2.

## Requirements

- Windows with MSVC 2022 64-bit (VS 2022 Build Tools) and Windows SDK.
- CMake (the VS Build Tools copy is used by the build script).
- Qt 6.8.3 for MSVC 2022 64-bit, installed at `C:/Qt/6.8.3/msvc2022_64`.
  To install it:

  ```sh
  python -m pip install --user aqtinstall
  python -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O C:/Qt
  ```

- WSL2 Debian with `esp-emu` v1.6.0. The default run folder is
  `/home/agent/esp-emu-run/es3c28p` and holds `board.json`, the five `.wasm`
  parts, `lcdwiki_es3c28p_demo.bin`, and `card.img`.

## Build

From the fork root, in Git Bash:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/es3c28p-gui/build.ps1
```

The script configures CMake with the Visual Studio 17 2022 generator,
builds `Release`, runs `windeployqt` next to the exe, and runs the tests.
It stops with a non-zero exit code if a test fails. Output:

```text
tools/es3c28p-gui/build/Release/es3c28p-gui.exe
```

`build/` is ignored by git.

## Tests

`es3c28p-gui-tests.exe` runs small checks without the emulator:

- render reply parsing and changed-row framebuffer copy;
- adaptive render polling state (25 ms idle, 5 ms bursts of 40 polls);
- ping-priority flow over loopback with a fake control server: first ping
  after the first render reply, ping at an empty queue, deferred next render
  while the ping is in flight, queue drain with other commands, and the
  render poll resumes after the ping reply;
- WSL process commands (pid tag, start script, stop script, arguments).

`build.ps1` runs the tests and prints the number of checks. To run them by
hand: `build/Release/es3c28p-gui-tests.exe`.

## Run

Start `tools/es3c28p-gui/build/Release/es3c28p-gui.exe`.

- **Start**: launches `esp-emu` in WSL with
  `--uart-tcp 127.0.0.1:5555 --control-tcp 127.0.0.1:5556`, then connects
  the control and UART sockets. The Linux process is named
  `es3c28p-gui-<app pid>` (with `exec -a`) so Stop only kills the instance
  this app started.
- **Stop**: disconnects the sockets and stops the process this app started.
  In attach mode it only disconnects. The WSL stop helper runs in the
  background: the window stays responsive and the status bar shows
  `Stopping emulator...`. Start stays disabled until the stop finishes.
- **Attach...**: connects to an emulator that is already running on a host
  and two TCP ports. Use this when you started `esp-emu` yourself with
  `--uart-tcp` and `--control-tcp`. If this app has a local emulator running,
  Attach stops it in the background and then connects to the attached one.
- **Window close**: if the local emulator is running or stopping, the window
  ignores the close request, starts or waits for the background stop, and
  closes itself when the stop finishes. The window stays responsive while
  the status bar shows `Stopping emulator...`.
- **Reset**: sends `reset` on the control channel.
- **EN low / EN high**: sends `en low` (hold the chip in reset) and
  `en high` (let it boot).
- **Screenshot**: saves the current panel image as a PNG.
- **Zoom**: Fit, 1x (240 x 320), or 2x (480 x 640). Scaling uses nearest
  neighbour, so pixels stay sharp.
- **Mouse on the canvas**: left press sends
  `part touch input down:X,Y`, drag sends `move:X,Y`, and release sends
  `up`. Coordinates are the native 240 x 320 panel pixels.
- **UART log dock**: shows lines from UART0. Gray `[gui]` lines are app
  messages (connection state, reset, EN, first frame, first ping, touch
  latency). `[emu]` lines are emulator stderr. The dock can be dragged out
  into its own window. "Pause log" freezes firmware lines; "Clear" empties
  the log.
- **Status bar**: link state, last `STAGE:` line, ping round-trip time,
  last display frame time and row count, panel coordinate under the mouse,
  and touch-to-log time.

The app uses one control socket and one UART socket. The control thread
polls `part display render` with one request in flight, applies only
changed rows to a 240 x 320 RGBA image, and paints that in the canvas.
A ping is sent only when no other control request is pending. The first
ping waits for the first render reply. When a ping is due, the next render
poll waits until the ping finishes. So the ping value is the
control round trip and does not include render time. The first ping log line
is written after the first frame.
The poll has a 25 ms idle gap and a 5 ms burst for 200 ms after a frame
change or touch input, to keep idle CPU low and touch response quick.

## Measured on 2026-12-23 (WSL emulator)

- Ping: 1.3 to 6.3 ms on loopback.
- First full frame (320 rows): 9.2 to 13.0 ms. Changed-row frames: 2.0 to
  6.2 ms (15 to 116 rows).
- Mouse press to first `TOUCH:` log line: 9.9 to 24.7 ms.
- Reset to `STAGE: ready`: 4.6 to 4.8 s (includes about 3.75 s of melody).
- EN high to `STAGE: ready`: 4.7 to 4.8 s. With EN low, the chip stays in
  reset and the firmware does not boot.
- Idle CPU of the app: 1.56% of one core (owned emulator) and 2.19%
  (attached emulator), over 5 s.
- Screenshot: 240 x 320 PNG (1,068 bytes) with the expected bar colors.

I retested Start, touch, Stop, Attach, Reset, EN low/high, and Screenshot
on the rebuilt app after the code review. The results were the same.

After the non-blocking Stop and close change, I retested Stop and Attach on
the rebuilt app. Stop during startup showed `Stopping emulator...` while the
window answered normally, and Stop on a connected emulator returned to
`Stopped` with no emulator process left. Closing the window during a stop
left the window responsive, then it closed itself with no emulator process
left. Attach worked to an external emulator (default ports 5555/5556), from
a running local emulator to an external emulator on 5565/5566, and Stop in
attached mode disconnected without stopping the external emulator. The
unit checks still passed.

## WSL networking

WSL2 is in mirrored networking mode here, so Windows reaches the ports
bound to `127.0.0.1` inside WSL directly. `--uart-tcp` accepts one client
at a time; the app holds that client while connected.

## Settings

Host, UART port, control port, WSL distro, and run folder are saved with
`QSettings` (organization `OZtistic`, app `es3c28p-gui`). Only the attach
dialog edits the ports now. Window layout is saved in M2.

## Not in M1

- Battery, SD card, LED, audio, microphone, Wi-Fi, and BT panels.
- Live audio playback.
- Flashing the real board.
