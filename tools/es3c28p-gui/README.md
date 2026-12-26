# ES3C28P desktop wrapper (fixed dark layout with cards and wires)

A Qt 6 Windows app that shows the emulated ES3C28P LCD from the WSL
emulator. It turns mouse input into touch, shows the firmware UART log,
and controls the emulator process, chip reset, EN (chip reset pin), and
run folder setup.

It has the M0 and M1 core, the M2 parts (battery, SD card, LED, audio, and
Wi-Fi/Bluetooth), and a fixed dark web-like layout with wires.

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
  `/home/agent/esp-emu-run/es3c28p`. Setup copies the base files `board.json`,
  the five `.wasm` parts, and `card.img`. Start and Swap stage the selected
  firmware as `firmware.bin` and optional `firmware.elf`.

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

- render reply parsing (direct hex decode to RGBX8888) and changed-row
  framebuffer copy;
- adaptive render polling state (25 ms idle, 5 ms bursts of 40 polls);
- battery state reply parsing (`adc_mv`, `battery_mv`, optional load and
  resistance fields, field order, bad replies);
- audio codec state reply parsing (`playing`, level, volume, mute, amplifier,
  rates, microphone enabled and muted state, microphone tone, field order,
  bad replies), PCM WAV header parsing
  (format fields, missing chunks, malformed headers), and live audio
  sample-rate fallback and codec play-rate updates;
- LED state reply parsing (`frames`, `pixels`, pixel colors, field order, bad
  replies);
- radio emulator line parsing (Wi-Fi SoftAP security and SSID, BLE
  interception and no-symbol lines, field checks, malformed lines);
- SD card UART line parsing (`SD: mounted`, `SD: file`, `SD: no card`, card
  replacement, malformed lines);
- BLE controller settings (built-in, external TCP, external Linux adapter,
  default host and port) and backend labels;
- Setup run file checklist (base files only: `board.json`, the five `.wasm`
  parts, default and selected `card.img`, missing states), the Start run folder
  check script and output parsing, and the active firmware run files
  (`firmware.bin` and optional `firmware.elf`);
- firmware library (built-in Demo and CoreMark, custom entries, no active
  selection until one is chosen, duplicate name suffixes, the 16-entry limit,
  ELF auto pairing in the `.bin` folder and its `build/` folder, `Ready`,
  `No ELF`, and `Missing` status, settings save and load, and the WSL staging
  script with temp copies, non-empty checks, atomic rename, and removal of an
  old `firmware.elf`);
- ping-priority flow over loopback with a fake control server: `part display
  input redraw` and the first render on connect, first ping after the first
  render reply, ping at an empty queue, deferred next render while the ping
  is in flight, queue drain with other commands, command reply routing, and
  the render poll resumes after the ping reply;
- WSL process commands (pid tag, start script with the esp-emu check, ELF,
  BLE backend, and live WAV capture, WSL path conversion, stop script,
  arguments).

`es3c28p-gui-smoke.exe` runs a smoke test of the real window against fake
control and UART servers and a fake emulator process. It triggers Start, Stop,
and Attach, then checks the status text, action states, server connections,
control commands, and settings. It also covers the Firmware dialog and the
custom firmware swap flow, including the top bar firmware label, staged names,
the optional ELF, and the attached and stopped swap limits. It also checks the
fixed dark layout (no dock widgets, all cards visible, wire overlay with seven
wires, top bar buttons and menus, card titles and subtitles, card collapse and
expand with the chevron, card positions, console buttons, zoom and rotate
buttons), geometry save and restore, save timing when closing during a stop,
and invalid geometry fallback. It exits with a non-zero code on failure.

`build.ps1` runs both test programs and prints the number of checks. To run
them by hand: `build/Release/es3c28p-gui-tests.exe` and
`build/Release/es3c28p-gui-smoke.exe`.

## Run

Start `tools/es3c28p-gui/build/Release/es3c28p-gui.exe`.

- **Start**: stages the selected firmware in the WSL run folder as
  `firmware.bin` and, when it has an ELF, `firmware.elf`, then launches
  `esp-emu` in WSL with `--firmware firmware.bin`,
  `--uart-tcp 127.0.0.1:5555 --control-tcp 127.0.0.1:5556`, and
  `--elf firmware.elf` when the firmware has an ELF. It then connects the
  control and UART sockets. It adds `--ble-hci <backend>` only when Setup
  selects an external BLE controller. The start script first runs
  `command -v esp-emu`; if it is missing, the script prints an error and
  exits with code 127, and the state becomes Failed. The Linux process is
  named `es3c28p-gui-<app pid>` (with `exec -a`) so Stop only kills the
  instance this app started. The staging script copies both files to temp
  names, checks that they are not empty, renames them to the stable names,
  and removes an old `firmware.elf` when the selected firmware has no ELF.
  Before launch, Start also checks the run folder in WSL for the base files
  in the Setup list (`board.json`, the five `.wasm` files, and `card.img`)
  and for the staged firmware files. If a file is missing, it shows a plain
  message with an **Open Setup** button instead of starting. The check stops
  after 30 s, to give a cold WSL start time to finish. If the check fails,
  the dialog shows the exit code or timeout, the decoded text from `wsl.exe`,
  and numbered steps to fix the WSL distro or run folder in Setup. If the
  selected firmware files are missing or empty, Start shows a message with an
  **Open Firmware** button and does not start.
- **Stop**: disconnects the sockets and stops the process this app started.
  In attach mode it only disconnects. The WSL stop helper runs in the
  background: the window stays responsive and the top bar shows
  `Stopping emulator...`. Start stays disabled until the stop finishes.
- **Attach...**: connects to an emulator that is already running on a host
  and two TCP ports. Use this when you started `esp-emu` yourself with
  `--uart-tcp` and `--control-tcp`. If this app has a local emulator running,
  Attach stops it in the background and then connects to the attached one.
- **Setup...**: edits the WSL distro, run folder, card image, and BLE
  controller. **BLE controller** selects `Built-in virtual controller` (no
  `--ble-hci`), `External controller (TCP)` (passes
  `--ble-hci tcp:<host>:<port>`, default `127.0.0.1:9544`; start Bumble
  (`tools/bumble_test.py`) before Start), or `External Linux
  adapter` (passes `--ble-hci <adapter>`, default `hci0`). **Browse...** picks
  a `.img` file for the SD card; an empty Card image field uses
  `examples/boards/lcdwiki_es3c28p/card.img` in the repo. The dialog has two
  sections: **Connection** (WSL distro, run folder, card image, Bluetooth
  settings) and **Run files**. The **Files to copy** list shows the base run
  files (`board.json`, the five `.wasm` parts, and `card.img`) as found or
  missing before any copy. It does not copy firmware; Start and Swap stage the
  selected firmware. Hover a row to see its path. A missing selected card
  image is an error; a missing repo default card image is optional.
  **Check and copy files** is the one action button. It copies `board.json`,
  the five part `.wasm` files, and the selected card image (or the repo
  default when present) to the run folder as `card.img`. It then checks that
  every copied file exists in the run folder,
  and runs `wsl.exe -d <distro> -- bash -lc "command -v esp-emu"`. It walks
  up from the exe location until it finds the repo root (the folder with
  `examples/boards/lcdwiki_es3c28p/board.json`). The copy and the esp-emu
  check run in the background, so the dialog stays responsive. A progress
  bar and the status line show the current step: `copying files ... N of M`,
  `checking esp-emu in WSL`, then the result. The button, **Save**,
  **Cancel**, Esc, and the window close button are blocked until the work
  finishes, so a copy cannot stop halfway. A cold WSL start can take about
  6 s. The copy step stops after 20 s and the esp-emu check after 15 s; a
  timeout or a failure shows in the status line. **Save** keeps the settings;
  **Cancel** discards them.
- **Firmware: <name>**: the top bar button opens the **Firmware** dialog. The
  built-in entries **ES3C28P Demo** and **CoreMark** use the firmware files
  under `firmware/`. There is no active firmware at first run; choose one from
  the list or load a `.bin`. **Load .bin...** adds a custom entry (up to 16),
  makes it the active firmware for the next Start, and uses the `.bin` base
  name; duplicate names get ` (2)`, ` (3)`, and so on. Long names are shortened
  with `...` in the top bar button, but the duplicate suffix stays visible.
  The ELF pair is optional and is found automatically in
  the `.bin` folder as `<base>.elf`, then in `<base folder>/build/<base>.elf`.
  For a custom entry, **Choose ELF...** sets or replaces the ELF, **Clear ELF**
  runs it without an ELF, and **Remove** deletes the entry. The details box
  shows the paths, sizes, and status (`Ready`, `No ELF`, or `Missing`). If
  Start or Swap finds a missing ELF on a custom entry, the warning also has a
  **Clear ELF** button. **Use selected** saves the choice for the next Start.
  **Swap and restart** is enabled while a local emulator runs: it stops the
  emulator, waits for the control and UART links to close, stages the selected
  firmware, and starts it. In attached mode the dialog shows a note and Swap
  is disabled; when the emulator is stopped, Swap is hidden and **Use
  selected** changes the next Start firmware. The selection and custom
  entries are saved in settings.
- **Window close**: if the local emulator is running or stopping, the window
  ignores the close request, starts or waits for the background stop, and
  closes itself when the stop finishes. The window stays responsive while
  the top bar shows `Stopping emulator...`. The app saves the window size and
  position when it closes.
- **Fixed dark layout**: the window has a fixed web-like layout with a dark
  theme and no dock widgets. The top bar has the brand, the main buttons, and
  two menus. Below it, the stage has Speaker, LED, Battery, and Wi-Fi /
  Bluetooth cards on the left; the board (white body, screen, zoom and rotate
  buttons) in the center; and Display, Touch, and Storage cards on the right.
  Curved wires run from each card to the board. Each wire is dim gray until
  its part sends or gets input, then it lights in orange with moving dashes
  for a moment: while sound plays, on codec inputs (microphone mute, test
  tone), on battery voltage, load, resistance, or power source changes, and
  stays active from emulator start while the battery part is attached until Stop,
  disconnect, Reset chip, Restart + ready, or EN low. After a reset or EN low
  it stays dim until the next Start, Attach, or EN high. It also pulses on touch down,
  move, and up, on `SD:` UART lines, SD card insert or eject, and on Reset
  chip or Restart + ready. The LED
  wire stays dim until the loaded firmware sets the LED. The radio wire
  pulses on SoftAP and BLE emulator lines (the web page has no radio card).
  While only held wires animate, the overlay runs at 20 fps (50 ms) and
  repaints only the area of the moving wires. Short pulses use 60 fps (16 ms).
  A late control reply after Stop, disconnect, Reset chip, Restart + ready,
  or EN low does not change the Battery, LED, Speaker, or Display card state.
  The console panel is at the bottom. On startup the app restores only the
  saved window size and position. Invalid saved geometry falls back to the
  default size (1120 x 860). All part cards start collapsed as clear header rows
  with a chevron in the bottom-right corner. Each closed card shows one compact
  summary line of its main live values under the title; the line is hidden when
  the card opens. Long summary text is cut with `...`. The closed cards fit the
  default and minimum window sizes without squeezing. Click only the chevron to
  expand or collapse a card. Expanding or focusing a card adds only the space it
  needs and scrolls so the card starts cleanly at the top of the column.
  Collapsing a card returns its column to the top so all cards and wires can be
  seen again. Wires follow the visible card edges and move their board
  connection points to the cards in view; wires for cards outside the column
  viewport are hidden. The left and right card columns scroll with the mouse
  wheel when expanded cards are taller than the stage, without visible scroll
  bars, so card content is not squeezed.
- **Top bar**: **Start**, **Stop**, **Reset chip**, **Restart + ready**, and
  **Firmware: <name>** buttons; an **Emulator** menu with **Setup...**,
  **Attach...**, and **Always on top**; and a **Test tools** menu with
  **EN low**, **EN high**, **Tap center**, and **Battery 3.6 V**. **Reset chip** sends `reset` on the control
  channel. **Restart + ready** sends `reset` and logs when the firmware prints
  `STAGE: ready` (15 s timeout). **EN low** sends `en low` (hold the chip in
  reset) and **EN high** sends `en high` (let it boot). **Tap center** sends
  `part touch input down:120,160`, then `part touch input up` 80 ms later.
  **Battery 3.6 V** sends `part battery input set:voltage=3.60` and reads the
  state. **Reset chip**, **Restart + ready**, and **EN high** resend the
  selected battery Power setting, rest voltage, and internal resistance. The
  control actions are disabled until the control channel connects.
- **Display card**: a **Save screen PNG...** button saves the current panel
  image as a PNG. Under the board, **Fit**, **1x** (240 x 320), and **2x**
  (480 x 640) set the zoom. Scaling uses nearest neighbour, so pixels stay
  sharp. In landscape the sizes are 320 x 240 and 640 x 480. **Rotate to
  landscape / Back to portrait** toggles the view between portrait (240 x 320)
  and landscape (320 x 240). From portrait it turns the picture 90 degrees
  anticlockwise and the button reads **Back to portrait**. Click it again to
  return to portrait. Zoom, mouse touch coordinates, and **Save screen PNG...**
  use the shown orientation; a landscape screenshot is a 320 x 240 PNG.
- **Touch card**: a **Tap center** button sends the same tap as the Test tools
  menu. The card shows `Ready.` when the control link connects.
- Every top bar button, pill, menu item, and card control has a tooltip that
  says what it does. Before Start, each card shows a short note
  (`Press Start to run the firmware.`) and its summary line shows `Press Start`
  instead of blank values.
- **Mouse on the canvas**: left press sends
  `part touch input down:X,Y`, drag sends `move:X,Y`, and release sends
  `up`. Coordinates are the native 240 x 320 panel pixels.
- **Battery card**: the **Power** selector sets the real power source and
  prefixes the summary line. **USB powered** sends `part battery input
  set:usb-power=1`: USB carries the system load, so the cell has no load
  drop. **Battery** sends `part battery input set:usb-power=0`: the cell
  carries the stored load, so the terminal voltage and ADC drop under load.
  The **Battery model** selector has 1S Li-ion presets that set the
  rest voltage and internal resistance. The app polls `part battery state`
  every 500 ms and syncs the selector with the reported rest voltage
  `ocv_mv` and `resistance_mohm`: it shows a preset when both match, and
  **Custom** when they do not. The reported resistance also updates the
  **Internal resistance** control. Moving either control shows **Custom**
  until a later report matches a preset. A state reply that arrives before a
  pending model change is sent does not overwrite the selected controls. The
  voltage slider is the cell rest
  (open-circuit) voltage, 3.00 to 4.20 V (10 mV steps). It sends `part
  battery input set:voltage=<volts>` 120 ms after the last change. The
  **load** slider is the system load, 0 to 400 mA (5 mA steps), and sends
  `part battery input set:load-ma=<mA>`. **Idle 40 mA** and **Wi-Fi TX
  355 mA** set the load slider to those values.   **Internal resistance** (0
  to 500 mΩ, default 150) sends `part battery input set:resistance-mohm=<mOhm>`.
  **Run sag test** applies load steps of 40, 160, and 355 mA on **Battery**
  power with the selected model. It waits for each `part battery state` reply
  and shows the measured drop and internal resistance for each step. The
  controls are disabled while the test runs. At the end it restores the saved
  Power setting and load. If no state reply arrives within 2 s, the test stops
  and restores the saved Power and load. A disconnect also stops the test and
  restores the controls; reconnect resends the selected settings.
  **Save profile...** saves the current rest voltage and internal resistance
  as a named profile in settings; the profile appears in the **Battery
  model** selector and can be reused after a restart. **Delete profile**
  removes the selected saved profile. Saved profiles are limited to 16 names
  of up to 40 characters and cannot use a preset name or `Custom`. Start,
  Attach, and reset keep saved profiles in settings, return the controls to
  the default model, and keep profiles available in the selector.
  The app shows the terminal battery and ADC mV, the drop in mV, and the rest
  voltage. The status line and summary line show `Warning: low cell voltage`
  at 3300 mV or lower, `Warning: high voltage drop` at 100 mV or higher drop,
  `Fault: low cell voltage` at 3000 mV or lower, and `Fault: high voltage
  drop` at 150 mV or higher drop. When both apply, both reasons are shown and
  fault wins over warning. Under load on battery power the voltage slider
  moves to the loaded terminal voltage; it ignores auto-moves while you drag
  it, and returns to the rest voltage when the load goes away or Power
  changes to **USB powered**. Recent samples shows up to 6 changed readings
  with the time (battery / ADC mV); the newest is on top. **Save CSV...**
  saves all samples from the current run as a CSV file with the columns
  `time,battery_mv,adc_mv,load_ma,model`. Time is local time with
  milliseconds, load is the reported cell load (0 mA on USB power), and
  model is the selected preset, saved profile name, or `Custom`. The controls
  are disabled until the control channel connects. Start and Attach reset
  Power to **USB powered**, Battery model to **1S Li-ion 3.7 V**, rest
  voltage to 3.70 V, load to 0 mA, and resistance to 150 mΩ. When the control
  channel connects, the app sends the selected Power setting, load, rest
  voltage, and internal resistance to the battery part. **Reset chip**,
  **Restart + ready**, and **EN high** resend the selected Power setting,
  load, rest voltage, and internal resistance. Stop or a control disconnect
  clears the readback, sample log, and health status and disables the
  controls.
- **Speaker card**: shows the ES8311 codec state from `part codec state`,
  which it polls every 500 ms. It shows `State: playing` or `State: silent`,
  the level in dBFS, the volume in dB, mute and amplifier state, the play and
  record rates, the microphone state, and the microphone tone. It shows
  `Microphone: enabled, muted` while the firmware keeps the microphone
  hardware on and muted. The microphone button shows **Unmute microphone**
  or **Mute microphone**, sends `part codec input set:mic-muted=0` or `=1`,
  and reads the state again. It is disabled when the microphone is off.
  **Test tone** sets a microphone tone from 0 to
  8000 Hz; 0 is `Off`. A change sends `part codec input set:tone-hz=<Hz>` and
  reads the state again. The control is disabled until the control channel
  connects, and while the microphone is muted. Start clears the tone. Attach
  clears the card, then shows the attached emulator's current state and tone.
  Stop or a control disconnect resets the labels and disables the control. For a
  local Start, the wrapper passes `--part-wav codec=<temp WAV>` to esp-emu and
  plays the growing mono 16-bit PCM file on the default Windows audio device
  with a WaveOut sink. It waits for the first valid codec play rate from
  `part codec state` before it opens the audio device. If no valid rate
  arrives within 2 seconds after the placeholder WAV appears, it uses
  16 kHz.
  `Live audio:` shows `Starting`,
  `Playing`, `-`, or `Unavailable`. Stop, a process exit, or closing the
  window stops playback and removes the temp WAV. Attach has no live audio
  because the wrapper did not start that emulator.
- **LED card**: shows the WS2812 state and color from the firmware. It polls
  `part led state` every 500 ms and shows `State: set` after a frame latches,
  `State: no frame` before that, the frame and pixel counts, and the color
  swatch and hex for the first pixel. Start, Attach, Stop, or a control
  disconnect resets it to `-`.
- **Wi-Fi / Bluetooth card**: shows the emulator Wi-Fi SoftAP details from
  the Start output line `WiFi SoftAP: <security> for SSID '<ssid>'`:
  `Wi-Fi: SoftAP`, the SSID, and the security text. It shows `Wi-Fi: -` until
  that line arrives. For BLE it shows the selected backend from Setup and
  `BLE state: ELF passed` at Start when the firmware has an ELF, or
  `BLE state: No ELF` for bin-only firmware. If the emulator prints a BLE log line,
  the state changes to `N functions intercepted` or `No BLE symbols in
  firmware`. Start, Attach, Stop, or an emulator exit clears the radio details
  to `-`. A control disconnect keeps the radio details. Attach cannot read the
  Start line, so the radio details stay at `-`.
- **Storage (SD) card**: shows the card image file from Setup and whether the
  card is inserted in slot 1. Start and Attach read the size of `card.img` in
  the run folder, so the card shows the real size used by the emulator even
  when the Setup card image is not set. **Eject card**
  and **Insert card** send `sd eject` and `sd insert card.img,slot=1` on the
  control channel. These commands work with any loaded firmware and do not
  need firmware output; the board file puts `card.img` in slot 1 at emulator
  start. After Insert card, press Reset chip if the firmware does not mount
  the card again.
  Firmware that prints SD lines can add a mount report: `SD:
  mounted <n> MiB`, `SD: file <name>`, `SD: no card (...)`, and `SD: could
  not list ...`. The card also shows `Mounted: no` with a plain note when the
  image is invalid (`Card image is invalid or unreadable.`) or when `card.img`
  is missing from the run folder (`card.img is missing from the run folder.`).
  It skips root file names with non-printable characters and shows
  `Card root looks corrupt: non-printable file names skipped.`
  Start, Attach, Stop, and a control disconnect reset the card state. A UART
  disconnect alone does not reset it.
  On Attach to an emulator that already booted, the card shows the direct
  image and slot state, and notes `Attached to a running emulator. Press Reset
  chip to read the card.` until a Reset prints SD lines again.
- **Console (UART log)**: shows lines from UART0, with the last line shown
  next to the `Console` title. Dim gray `[gui]` lines are app messages
  (connection state, reset, EN, first frame, first ping, touch latency).
  `[emu]` lines are emulator stderr. Lines are colour-coded on screen only,
  and the stored line text is unchanged: bright green `STAGE:` progress lines
  (bold green for `STAGE: ready`), blue `TOUCH:` lines, purple `SD:` lines,
  orange `BATTERY:` lines, yellow `warning`/`W (` lines, and bold light red
  for `error`, `panic`, `assert`, `Guru Meditation`,
  `timed out`, `failed`, `stalled`, or `abort` lines (in firmware, `[gui]`,
  and `[emu]` lines). Long lines wrap on screen only; the stored lines and
  copy text stay the same. **Wrap** turns line wrap on or off (on by
  default). **Pause log** freezes firmware lines. **Clear** empties the log.
  **Save...** writes the log as plain UTF-8 text to a file (default name
  `es3c28p-uart-<date>-<time>.log` in Documents) and logs
  `[gui] log saved: <path>` or `[gui] log save failed: <path>`.
- **Status pills (top bar)**: session state, last `STAGE:` line, panel
  coordinate under the mouse, touch-to-log time, ping round-trip time, and
  last display frame time and row count. States are Stopped, Starting (15 s
  timeout), Connected, Stalled (control replies time out), Stopping, and
  Failed.

The app uses one control socket and one UART socket. The control thread
polls `part display render` with one request in flight, decodes the reply
hex directly into a 240 x 320 RGBX8888 image, and repaints only the changed
rows in the canvas. On each connect it sends `part display input redraw`
before the first render, so a new or re-attached window gets all 320 rows
and does not stay black. A control reply has a 3000 ms timeout. On timeout
the app logs it, aborts the socket, shows `Stalled, retrying control...`,
and reconnects. The state stays Stalled until a reply arrives again; that
reply also includes a full redraw.
A ping is sent only when no other control request is pending. The first
ping waits for the first render reply. When a ping is due, the next render
poll waits until the ping finishes. So the ping value is the
control round trip and does not include render time. The first ping log line
is written after the first frame.
The poll has a 25 ms idle gap and a 5 ms burst for 200 ms after a frame
change or touch input. Touch input also sends an immediate render request,
so the idle gap does not add touch latency. The 5 ms burst keeps follow-up
frames quick. The first frame and first paint log lines include decode time
and paint time.

## Measured on 2026-12-23 (WSL emulator)

The first numbers were measured before the paint and poll changes.

- Ping: 1.0 to 2.4 ms on loopback after the priority ping change. Earlier
  run: 1.3 to 6.3 ms.
- First full frame (320 rows): 11.0 to 15.0 ms after direct decode, with
  decode 1.8 to 2.6 ms and first paint 0.7 to 0.8 ms. Earlier run: 9.2 to
  13.0 ms. Changed-row frames: 4.4 to 6.5 ms (15 to 47 rows); earlier run
  2.0 to 6.2 ms (15 to 116 rows).
- Mouse press to first `TOUCH:` log line: 9.9 to 24.7 ms.
- Reset to `STAGE: ready`: 4.6 to 4.8 s (includes about 3.75 s of melody).
- EN high to `STAGE: ready`: 4.7 to 4.8 s. With EN low, the chip stays in
  reset and the firmware does not boot.
- Idle CPU of the app at the 25 ms poll: 1.56% of one core (owned emulator)
  and 2.19% (attached emulator), over 5 s. At the 15 ms poll it was 4.06%
  owned and 5.94% attached over 5 s (4.53% and 4.69% over 10 s). The 15 ms
  poll cost two to three times more idle CPU and did not change touch
  latency, so the poll is 25 ms again.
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

After the setup, timeout, and redraw changes, I retested on the rebuilt app:
Setup Check esp-emu found esp-emu and Copy run files copied the base files
(no `card.img` in the repo). Start showed the first frame, decode time,
first paint, and first ping with no redraw errors. A touch drag left no
trail and the frame readout showed 15 rows. Attach showed a full 320-row
frame and the colour bars, not a black screen. With the external emulator
paused (`kill -STOP`), the control reply timed out after 3000 ms and the
state stayed `Stalled, retrying control...`. After `kill -CONT`, a reply
arrived, the state returned to Connected (attached), and the full redraw
arrived. The unit checks still passed. The firmware headless check passed
46 checks earlier. Idle CPU was measured at 15 ms later, then the poll was
set back to 25 ms: see the idle CPU note above.

After the firmware tool change, I retested the built app in the live window.
Start ran the Demo firmware to `Stage: ready`. The Firmware dialog swapped to
CoreMark: the UART log showed `COREMARK: result iterations=11000
time_ms=12873 score=854.50 errors=0`, the screen showed `PASS`, and the WSL
run folder staged `firmware.bin` (306112 bytes) and `firmware.elf` (4557932
bytes). A second swap returned to ES3C28P Demo and reached `Stage: ready`, with
staged `firmware.bin` (463360 bytes) and `firmware.elf` (6171368 bytes). The
unit checks passed (671) and the smoke checks passed (803). After the code
review, the unit checks passed (697) and the smoke checks passed (835). The
live swap test above used the build before that review.

## WSL networking

WSL2 is in mirrored networking mode here, so Windows reaches the ports
bound to `127.0.0.1` inside WSL directly. `--uart-tcp` accepts one client
at a time; the app holds that client while connected.

## Settings

Host, UART port, control port, WSL distro, run folder, card image path, BLE
controller settings (mode, TCP host and port, adapter), firmware selection,
custom firmware entries (`firmware/customEntries`, `firmware/selectedId`), and
window geometry are saved with `QSettings` (organization
`OZtistic`, app `es3c28p-gui`). Only the attach dialog edits the ports now.

## Not in M1

- Wi-Fi controls or live Bluetooth link state (esp-emu 1.6.0 logs the
  SoftAP configuration and BLE interception lines, not association or
  connection state).
- Microphone WAV file input (the Speaker card can inject a test tone only;
  the firmware keeps the microphone muted).
- Flashing the real board.
