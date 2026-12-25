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

- Top bar: `ESP-ES3C28P` brand, a tag line, the **Start** and **Reset chip**
  buttons, a status pill, and a screen pill in frames per second.
- Stage: the board in the middle, with the 240 x 320 LCD in a white body.
  Click or drag on the LCD to touch. Under the LCD is the panel pill and a
  **Rotate to landscape** button: it turns the picture 90 degrees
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
  - Storage: **Pick card image** and **Save card image** buttons, with the
    mount report.
- Console at the bottom: the UART log, with the last line in the header and
  a bar for **Wrap**, **Pause log**, **Clear**, and **Save...**.

Before Start, each card shows only the note `Press Start to run the demo.`
After Start, the values and controls appear. Every control has a tooltip
that says what it does.

At narrow widths, below 1230 px, the board goes on top and the cards sit
under it in two columns.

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

## Publish to GitHub Pages

The workflow `.github/workflows/es3c28p-pages.yml` publishes this page when
`main` changes in `tools/es3c28p-web/` or its inputs. It can also be run by
hand from the Actions tab.

The job builds the demo firmware in the `espressif/idf:v6.1.1` container and
builds the five part `.wasm` files. Then it runs `stage.ps1`, removes
`serve.py`, and uploads the staged `www/` folder as the Pages artifact.
Built `.bin` and `.wasm` files stay out of git. The test screen PNG in
`test-screens/` is in git because the firmware build needs it.

## Run locally

```sh
cd tools/es3c28p-web/www
python serve.py 8080
```

Open <http://127.0.0.1:8080/es3c28p.html> in a browser and click **Start**.
The site root `/` also opens the page through `index.html` and a redirect.
The server listens on `127.0.0.1` only. It sends `Cache-Control: no-store`
and the correct MIME type for `.wasm` files.

## Manual check list for M1

1. Click **Start**. The status pill goes to `running` with a green dot,
   Display and Touch show `Ready.`, and the five cards fill in.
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
   `TOUCH: released`.
9. Storage: click **Pick card image**, choose a FAT card image, and read
   the note. Click **Reset chip**. The log shows `chip reset`, then
   `SD: mounted <n> MiB` and `SD: file <name>`; the note shows
   `Mounted: yes`. **Save card image** downloads the card image.
10. Click **Save screen PNG**. The browser downloads a 240 x 320 PNG of the
    screen (320 x 240 in landscape).
11. Console: **Pause log** holds new lines; **Resume log** shows them.
    **Wrap** turns line wrap on and off. **Clear** empties the log.
    **Save...** downloads the UART log as `es3c28p-uart-<time>.log`.
12. Tap the LCD. The test screen redraws at once, the log shows
    `TOUCH:` and `SCREEN:` lines, and the Touch wire lights up. Drag also
    prints `TOUCH:` lines.
13. Click **Rotate to landscape**. The picture turns 90 degrees anticlockwise
    and the white body becomes 320 x 240. The button reads **Back to
    portrait**. Tap the top-left corner: the panel reports x=239 y=0. Click
    **Back to portrait** to return to portrait.

Without a picked card image, the firmware prints `SD: no card (...)` and
continues. The page does not bundle or make a card image.

## M1 scope

M1 adds the Battery panel with load-drop controls and samples, the LED
swatch, Listen-only audio with microphone status (enabled and muted), the
SD card picker and Save card image, Save screen PNG, log colour, wrap,
pause, clear and save, Tap center, Battery 3.6 V, and Reset chip. Zoom
controls, microphone input or a test tone, and a Wi-Fi relay are not in
this version.

## Files

- `es3c28p.html`, `es3c28p.js`, `es3c28p.css`: the page and logic.
- `index.html`: a small redirect from the site root to `es3c28p.html`.
- `stage.ps1`: builds or finds the inputs and creates the staged folder.
- `serve.py`: local no-cache static server on `127.0.0.1`.
- `README.md`: this file.
