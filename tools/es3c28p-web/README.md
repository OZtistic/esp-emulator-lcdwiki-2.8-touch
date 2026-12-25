# ES3C28P browser app

A static browser page for the ES3C28P board. The page runs the demo firmware
inside the emulator's WebAssembly build. It uses five part workers: display,
touch, codec, LED, and battery. This is milestone M1: run, show, and use the
board controls.

The page is independent of the Qt desktop app in `tools/es3c28p-gui/`. It
uses only the shared board file, firmware image, part `.wasm` files, and the
pinned emulator release runtime.

## Layout and look

The page copies the layout of the supplier's board page
(`mosaico/index.html` in the esp-emu v1.6.0 release), with the same look and
parts:

- Top bar: `ESP-ES3C28P` brand, a tag line, the **Start**, **Reset chip**,
  and **Restart + ready** buttons, a status pill, a stage pill, a panel
  pill, and a screen pill in frames per second. While loading, **Start**
  is disabled and reads `Starting...`. While the emulator runs, **Start**
  reads **Stop**; click it to stop the emulator and return the page to the
  idle state. The stage pill shows the
  last firmware stage value, for example `ready`. The panel pill shows the
  last touch point in panel pixels, for example `120,160`.
  **Restart + ready** restarts the chip and waits for the firmware
  `STAGE: ready` line, with a 15 s timeout.
- Stage: the board in the middle, with the 240 x 320 LCD in a white body.
  Click or drag on the LCD to touch. Focus the LCD and use the arrow keys to
  move the touch point by 8 px, then Enter or Space to tap. Under the LCD
  are the panel pill, the **Fit**, **1x**, and **2x** zoom buttons, and a
  **Rotate to landscape** button. **1x** shows 240 x 320, **2x** shows
  480 x 640, and **Fit** scales
  the screen to stay inside the window; the sizes swap in landscape.
  The rotate button turns the picture 90 degrees
  anticlockwise into a 320 x 240 landscape body and the button changes to
  **Back to portrait**. A second click turns it back to portrait. Touch and
  **Save screen PNG** follow the shown orientation. Part cards sit around
  the board:
  Speaker, LED, and Battery on the left; Display, Touch, and Storage on the
  right. Lines join each card to the board.
  - Speaker: **Listen** button, level meter, codec note, microphone
    status, and a **Mute microphone** / **Unmute microphone** button that
    sends `set:mic-muted=0` or `=1` to the codec part. The firmware starts
    with the microphone on and muted. There is no microphone capture.
  - LED: colour swatch, hex colour, state, frames, and pixels.
  - Battery: rest voltage slider (3.00 to 4.20 V, 10 mV steps), **Idle
    40 mA**, **Wi-Fi TX 355 mA**, and **Battery 3.6 V** buttons, load slider
    (0 to 400 mA, 5 mA steps), internal resistance slider (0 to 500 mOhm,
    10 mOhm steps), readback (battery, ADC, drop, rest), and the six newest
    changed samples (battery / ADC).
  - Display: **Save screen PNG** button.
  - Touch: **Tap center** button.
  - Storage: **Pick card image**, **Create test card**, and **Save card
    image** buttons, with the mount report and mounted card name. **Save
    card image** is off while a new card waits for **Reset chip**.
- Console at the bottom: the UART log, with the last line in the header and
  a bar for **Wrap**, **Pause log**, **Clear**, and **Save...**.

Before Start, each card shows only the note `Press Start to run the demo.`
After Start, the values and controls appear. Every control has a tooltip
that says what it does. **Stop** stops the emulator, clears the LCD, the
cards, the readouts and the selected SD card, disables the run controls,
and changes the button back to **Start**. The log stays and adds a
`stopped` line. Zoom and rotation stay as they are.

At narrow widths, below 1230 px, the board goes on top and the cards sit
under it in two columns. The top bar wraps onto more rows so it does not
overflow. When 1x, 2x, or landscape is wider than the window, the board
scrolls sideways inside the stage so every pixel is reachable, while the
controls and cards stay in view. Fit keeps the board inside the window.

## Stage the assets

From the fork root in Git Bash:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/es3c28p-web/stage.ps1
```

`stage.ps1` finds the built `lcdwiki_es3c28p_demo.bin` and the five part
`.wasm` files. It builds a missing file first. Then it unpacks the pinned
`esp-emu` v1.6.0 browser release and copies the runtime, page files, board
file, firmware, and parts into `tools/es3c28p-web/www/`.

The script looks for `esp-emu-1.6.0-wasm.tar.gz` in Downloads and in the
system temp folder. If it is not there, it downloads it from the release
page. Use `-ReleaseArchive <path>` to select another archive file.

The staged `www/` folder is ignored by git. Do not commit it.

## Hosting

This app runs locally only. GitHub Actions and GitHub Pages are off for
this fork. The fork has no ES3C28P Pages workflow. Build and serve the page
on this computer with `start.py` (or `stage.ps1` and `serve.py`). Built
`.bin` and `.wasm` files stay out of git. The test screen PNG in
`test-screens/` is in git because the local firmware build needs it.

## Run locally

From the fork root, use the start script:

```sh
python tools/es3c28p-web/start.py
```

It runs `stage.ps1` when the staged page is missing or out of date, starts
`serve.py` on `127.0.0.1`, and opens the page in the default browser. Press
Ctrl+C to stop the server. If a port is busy, the script tries the next free
port. Use `--port 9000` to change the starting port and `--no-browser` to
skip opening the browser.

You can also start the staged folder by hand:

```sh
cd tools/es3c28p-web/www
python serve.py 8080
```

Open <http://127.0.0.1:8080/es3c28p.html> in a browser and click **Start**.
The site root `/` also opens the page through `index.html` and a redirect.
The server listens on `127.0.0.1` only. It sends `Cache-Control: no-store`
and the correct MIME type for `.wasm` files.

## Local browser check

`check.py` opens the staged page in a headless browser, runs the main
controls, and prints `PASS` or `FAIL` for each check. It starts `serve.py`
and makes a temporary 4 MiB test card image by itself. It checks the page
load and default zoom, Start and the LCD, the stage and touch point
readouts, zoom 1x/2x/Fit and window resize, narrow-window top bar fit
and horizontal scrolling, landscape rotation and touch, Tap center,
keyboard focus and arrow-key touch placement, the Battery Wi-Fi preset,
Console pause, wrap, and clear, Save screen PNG sizes, Create test card
mount and save, card pick with Save off until Reset chip, bad image
rejection, a second Reset chip, Restart + ready with the card mounted, and
Stop back to idle with a second Start.

```sh
python tools/es3c28p-web/check.py
```

Run `stage.ps1` first if `www/` is missing or out of date. The script exits
with code 1 when any check fails. It needs only Python and Edge, Chrome, or
Brave. Set `ES3C28P_BROWSER` to a browser path if the script cannot find one.

## Manual check list for M1

1. Click **Start**. The status pill goes to `running` with a green dot,
   Display and Touch show `Ready.`, the six cards fill in, including
   Storage, and the stage pill shows `ready`. The panel pill shows `-`.
   **Restart + ready** turns on, and **Start** changes to **Stop**.
2. The LCD shows the test screen and redraws it every 2 s. The log shows
   `SCREEN: 1/1 <file>` lines and the firmware lines with colours: `STAGE:`
   green (`STAGE: ready` bold), `TOUCH:` blue, `SD:` purple, `BATTERY:`
   orange, `E (` and warning lines yellow, error-word lines red and bold, and
   the `board:` line dim.
3. Speaker: click **Listen**. The button changes to `Listening`. Click it
   again to stop. The meter and note follow the codec state. The microphone
   line shows `Microphone: enabled at 16 kHz, muted.`
4. LED: the swatch shows the pixel colour with its `Color: #rrggbb` hex
   value, and the note shows state, frames, and pixels.
5. Battery: click **Wi-Fi TX 355 mA**. Load shows `355 mA`. With rest
   3.70 V and 150 mOhm, readback shows `Battery: 3647 mV`,
   `ADC: 1824 mV`, `Drop: 53 mV`, and a new top sample
   `HH:MM:SS 3647 / 1824 mV`. The rest slider moves to the loaded value.
6. Battery: click **Idle 40 mA** (`Drop: 6 mV`) and drag the sliders.
   Samples stay newest on top and stop at six.
7. Battery: click **Battery 3.6 V**. Rest shows `3.60 V (3600 mV)` and the
   readback follows the new voltage.
8. Touch: click **Tap center**. The log shows `TOUCH: x=120 y=160` and
   `TOUCH: released`. The panel pill shows `120,160`.
9. Clean machine: click **Create test card**. The note shows
   `Mounted: no · Selected: test-card.img (not mounted)` and **Save card
   image** stays off. Click **Reset chip**. The log shows `SD: mounted
   4 MiB` and `hello.txt`; the note shows `Mounted: yes · test-card.img`
   and **Save card image** turns on. Click it to download a 4 MiB card image.
10. With the test card mounted, click **Pick card image** and choose a FAT
    card image. The note shows `Mounted: yes · test-card.img` and
    `Selected: card.img (not mounted)`; **Save card image** turns off.
    Click **Reset chip**. The log shows `chip reset`, then `SD: mounted <n>
    MiB` and `SD: file <name>`; the note shows `Mounted: yes · card.img`,
    and **Save card image** turns on. Click it to download the new card
    image. If you choose a non-FAT file instead, the note shows `Card image
    looks invalid: ...`, and the mounted card and **Save card image** stay
    the same.
11. Click **Save screen PNG**. The browser downloads a 240 x 320 PNG of the
    screen (320 x 240 in landscape).
12. Console: **Pause log** holds new lines; **Resume log** shows them.
    **Wrap** turns line wrap on and off. **Clear** empties the log.
    **Save...** downloads the UART log as `es3c28p-uart-<time>.log`.
13. Tap the LCD. The test screen redraws at once, the log shows
    `TOUCH:` and `SCREEN:` lines, and the Touch wire lights up. Drag also
    prints `TOUCH:` lines. The panel pill follows the pointer in panel
    pixels and shows `-` after the pointer leaves the screen.
14. Click **Rotate to landscape**. The picture turns 90 degrees anticlockwise
    and the white body becomes 320 x 240. The button reads **Back to
    portrait**. Tap the top-left corner: the panel reports x=239 y=0 and the
    panel pill shows `239,0`. Click **Back to portrait** to return to
    portrait.
15. Click **2x**. The screen grows to 480 x 640 (640 x 480 in landscape) and
    stays sharp. Click **1x** to return to 240 x 320. Click **Fit** and
    resize the window: the screen stays inside the window in both
    orientations. Open and close **Console** with **Fit** on: the screen
    rescales. The panel pill and the 1x and 2x tooltips show the current
    panel size. At narrow widths, such as 446 px, **2x** (480 x 640) and
    landscape **2x** (640 x 480) scroll sideways inside the stage while
    the controls and cards stay in view, and **Fit** still fits inside the
    window. **Save screen PNG** still saves a
    240 x 320 PNG (320 x 240 in landscape).
16. With the picked card still mounted, click **Reset chip** a second time.
    The status stays `running`, the log shows `chip reset`, `SD: mounted`,
    and `SD: file`, and no `SDMMC host already has an SD card` line appears.
    **Save card image** still downloads the card image.
17. With the picked card still mounted, click **Restart + ready**. The log
    shows `chip reset`, `restart + ready: waiting for STAGE: ready`, then
    `restart + ready: STAGE: ready`. The stage pill shows `ready`, the status
    stays `running`, the card stays mounted, and no timeout line appears.
    Without a ready line within 15 s, the log shows
    `restart + ready: timed out waiting for STAGE: ready`.
18. Keyboard: press Tab until the LCD has a focus outline. Press the right
    arrow key: the pill moves from `120,160` to `128,160` (8 px). Press the
    down arrow key: `128,168`. Arrow keys stop at the panel bounds. Press
    Space or Enter: the log shows `TOUCH: x=128 y=168` and `TOUCH:
    released`. After **Rotate to landscape**, the arrow keys follow the
    shown orientation.
19. Click **Stop**. The status pill goes to `idle`, the stage, panel, and
    screen pills show `-` and `–`, the six cards show
    `Press Start to run the demo.` again, the LCD goes black, the run
    controls turn off, the log adds `stopped`, and the button reads
    **Start**. Click **Start** again: the firmware boots and the LCD draws
    again.

Without a picked or created card image, the firmware prints `SD: no card
(...)` and continues. The page makes a sample card on demand and does not
bundle a card file.

## M1 scope

M1 adds the Battery panel with load-drop controls and samples, the LED
swatch, Listen-only audio with microphone status (enabled and muted), the
SD card picker, Create test card, clear mounted/selected card state, and Save
card image, Save screen PNG, log colour, wrap, pause, clear and save, Tap
center, Battery 3.6 V, Reset chip,
Restart + ready, the **Start** / **Stop** toggle that returns the page to
idle, top bar stage and panel readouts, zoom controls (Fit, 1x,
2x, with sideways scrolling on narrow windows), and keyboard touch with
arrow-key placement and Enter/Space tap. Microphone input or a test tone,
and a Wi-Fi relay are not in this version.

## Files

- `es3c28p.html`, `es3c28p.js`, `es3c28p.css`: the page and logic.
- `index.html`: a small redirect from the site root to `es3c28p.html`.
- `stage.ps1`: builds or finds the inputs and creates the staged folder.
- `serve.py`: local no-cache static server on `127.0.0.1`.
- `start.py`: stages when needed, starts the server, opens the browser, and
  stops cleanly with Ctrl+C.
- `check.py`: local headless browser checks for the staged page.
- `README.md`: this file.
