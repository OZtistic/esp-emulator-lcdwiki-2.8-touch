# ES3C28P browser app

A static browser page for the ES3C28P board. The page runs the demo firmware
inside the emulator's WebAssembly build. It uses five part workers: display,
touch, codec, LED, and battery. This is milestone M0: run and show.

The page is independent of the Qt desktop app in `tools/es3c28p-gui/`. It
uses only the shared board file, firmware image, part `.wasm` files, and the
pinned emulator release runtime.

## Layout and look

The page copies the layout of the supplier's board page
(`mosaico/index.html` in the esp-emu v1.6.0 release), with the same look and
parts:

- Top bar: `ESP-ES3C28P` brand, a tag line, the **Start** button, a status
  pill, and a screen pill in frames per second.
- Stage: the board in the middle, with the 240 x 320 LCD in a white body.
  Click or drag on the LCD to touch. Part cards sit around the board:
  Speaker, LED, and Battery on the left; Display and Touch on the right.
  Lines join each card to the board.
- Console at the bottom: the UART log, with the last line in the header.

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

## Run locally

```sh
cd tools/es3c28p-web/www
python serve.py 8080
```

Open <http://127.0.0.1:8080/es3c28p.html> in a browser and click **Start**.
The server listens on `127.0.0.1` only. It sends `Cache-Control: no-store`
and the correct MIME type for `.wasm` files.

## Manual check list for M0

1. Click **Start**. The status pill goes from `idle` to `loading` and then
   `running` with a green dot. Each card note goes from `Waiting for Start.`
   to `Ready.`.
2. The console shows `board: display, touch, codec, led, battery attached`,
   then the firmware lines `STAGE: boot`, `STAGE: display ready`,
   `STAGE: touch ready`, `STAGE: audio ready`, `STAGE: led ready`,
   `STAGE: led set`, `STAGE: tone done`, `STAGE: sd ready` or `SD: no card`,
   `STAGE: battery ready`, and `STAGE: ready`.
3. The LCD shows the eight colour bars and the white border.
4. Press and drag on the LCD. A marker appears on the screen, the log
   shows `TOUCH: x=.. y=..` lines, and the Touch wire lights up. Release the
   pointer to see `TOUCH: released`.
5. The screen pill shows frames per second, for example `20 fps`.

Without a picked card image, the firmware prints `SD: no card (...)` and
continues. The page does not bundle or make a card image.

## M0 scope

M0 has the LCD canvas, touch input, the UART log, the status pill, the
screen pill, and the five parts. The other M1 controls
(battery, LED, audio Listen, SD card picker, Save PNG, more log controls,
and quick actions) are not in this version yet.

## Files

- `es3c28p.html`, `es3c28p.js`, `es3c28p.css`: the page and logic.
- `stage.ps1`: builds or finds the inputs and creates the staged folder.
- `serve.py`: local no-cache static server on `127.0.0.1`.
- `README.md`: this file.
