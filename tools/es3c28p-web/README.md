# ES3C28P browser app

A static browser page for the ES3C28P board. The page runs the demo firmware
inside the emulator's WebAssembly build. It uses five part workers: display,
touch, codec, LED, and battery. This is milestone M0: run and show.

The page is independent of the Qt desktop app in `tools/es3c28p-gui/`. It
uses only the shared board file, firmware image, part `.wasm` files, and the
pinned emulator release runtime.

## Layout and look

The page follows the layout of the esp-emulator browser page, in a black,
white, and grey palette with no accent colour:

- Header: brand mark and title, **Start** button, status pill, and readouts
  for the part count, the frame count, and the last pointer coordinate.
- Left panel: the five parts and their state.
- Centre panel: the 240 x 320 LCD canvas. Click or drag on it to touch.
- Right panel: the UART log, with the byte count and a **Clear** button.
- Footer: a short note and a link to this repo.

At narrow widths, below 860 px, the panels stack in one column. The header
readouts wrap as a group.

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

## Run locally

```sh
cd tools/es3c28p-web/www
python serve.py 8080
```

Open <http://127.0.0.1:8080/es3c28p.html> in a browser and click **Start**.
The server listens on `127.0.0.1` only. It sends `Cache-Control: no-store`
and the correct MIME type for `.wasm` files.

## Manual check list for M0

1. Click **Start**. The pill goes from `Loading...` to `STAGE: ready`, and
   the Parts panel reaches `5/5` with all rows at `ready`.
2. The UART log shows `STAGE: boot`, then `STAGE: display ready`,
   `STAGE: touch ready`, `STAGE: audio ready`, `STAGE: led ready`,
   `STAGE: led set`, `STAGE: tone done`, `STAGE: sd ready` or `SD: no card`,
   `STAGE: battery ready`, and `STAGE: ready`.
3. The canvas shows the eight colour bars and the white border.
4. Press and drag on the canvas. A marker appears on the screen, the log
   shows `TOUCH: x=.. y=..` lines, and the Pointer readout shows the last
   coordinate. Release the pointer to see `TOUCH: released`.
5. The Frame readout counts up as frames arrive.
6. Click **Clear**. The log becomes empty and the byte count shows `0 B`.
   New log lines keep arriving after the click, and the byte count counts
   them from zero.

Without a picked card image, the firmware prints `SD: no card (...)` and
continues. The page does not bundle or make a card image.

## M0 scope

M0 has the LCD canvas, touch input, UART log with Clear, the status pill
and readouts, the Parts panel, and the five parts. The other M1 controls
(battery, LED, audio Listen, SD card picker, Save PNG, more log controls,
and quick actions) are not in this version yet.

## Files

- `es3c28p.html`, `es3c28p.js`, `es3c28p.css`: the page and logic.
- `stage.ps1`: builds or finds the inputs and creates the staged folder.
- `serve.py`: local no-cache static server on `127.0.0.1`.
- `README.md`: this file.
