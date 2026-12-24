# CoreMark firmware for the LCDWIKI ES3C28P

ESP-IDF v6.1.1 firmware that runs the EEMBC CoreMark 1.0 benchmark on the
LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P) and shows it on the panel.

## What it does

1. Sets up the ILI9341V panel over SPI (same init as the demo firmware) and
   draws the CoreMark boot screen.
2. Starts a UI task on core 1. It redraws the 240 x 320 screen every 200 ms
   and prints progress to UART every second.
3. Runs CoreMark on core 0 with the 2K performance seed set and the
   component's `-O3 -fjump-tables -ftree-switch-conversion` flags.
   With the default `COREMARK_ITERATIONS=0`, CoreMark first calibrates the
   iteration count, then runs for 10 to 100 seconds.
4. Shows the final score, iteration count, run time and PASS or FAIL state
   on the LCD, and prints the standard CoreMark report to UART.

UART lines added by this firmware:

```
STAGE: boot
STAGE: display ready
COREMARK: start
COREMARK: calibrating
COREMARK: calibrating iter=<done>/<total> elapsed_ms=<ms>
COREMARK: running iterations=<N>
COREMARK: progress iter=<done>/<N> elapsed_ms=<ms>
COREMARK: result iterations=<N> time_ms=<ms> score=<score> errors=<n>
COREMARK: benchmark done
COREMARK: display done
```

## CoreMark component changes

`components/coremark/` is copied from `test_apps/coremark/components/coremark`
(Espressif idf-extra-components port, Apache-2.0), trimmed to the files the
build uses. Unused platform ports, Makefile, checksum file, HTML docs, the
upstream README, and the duplicate license copy are removed. The CoreMark
license stays in `LICENSE`. These changes are made for the display demo:

- `CMakeLists.txt`: `ITERATIONS` comes from the `COREMARK_ITERATIONS` CMake
  cache value (`0` by default, automatic iterations), and `main` is renamed
  to `coremark_main`.
- `coremark/core_main.c`: two weak hooks, `coremark_iteration_hook` (called
  after each timed iteration) and `coremark_result_hook` (called after the
  final report), connect the benchmark to the UI task. The benchmark
  algorithms are not changed. The hook call per iteration has a small cost,
  so this is a visual demo build, not a submission run.

## Build

From Git Bash, in the fork root:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/build-coremark-firmware.ps1
```

The script sources `C:\esp\v6.1.1\esp-idf\export.ps1`, builds the project,
runs `idf.py merge-bin -o merged_flash.bin`, and copies the image to
`coremark_es3c28p.bin` here. The ELF is at
`build/coremark_es3c28p.elf`.

To run a fixed number of iterations, pass `-Iterations N`:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/build-coremark-firmware.ps1 -Iterations 100
```

## Run in the emulator or GUI

In WSL, put `board.json`, the five part `.wasm` files (`ili9341`, `ft6336g`,
`es8311`, `ws2812`, `battery`) and `card.img` in one folder, then run:

```sh
esp-emu --chip esp32s3 --firmware coremark_es3c28p.bin \
    --elf coremark_es3c28p.elf --psram-size 8M --cosim-board board.json \
    --uart-tcp 127.0.0.1:5555 --control-tcp 127.0.0.1:5556
```

`tools/es3c28p-gui` starts fixed file names from its run folder
(`lcdwiki_es3c28p_demo.bin` and `lcdwiki_es3c28p_demo.elf`). To run this
firmware in the GUI, use a separate run folder and copy the CoreMark files
there under those names:

```sh
cp coremark_es3c28p.bin lcdwiki_es3c28p_demo.bin
cp build/coremark_es3c28p.elf lcdwiki_es3c28p_demo.elf
```

Then set the run folder in the GUI Setup dialog and click Start. The LCD
shows `CALIBRATING`, `RUNNING` with iteration progress and a bar, then
`RESULT` with the score and `PASS` or `FAIL`. The UART log shows the full
CoreMark report.

## Notes

- The display is drawn only by the UI task on core 1; the LCD flush takes
  about 30 ms at 40 MHz SPI, so LCD updates slightly reduce the measured
  score.
- `CONFIG_ESP_TASK_WDT_INIT=n` stops the task watchdog during long CoreMark
  loops.
- Score is `iterations * 1000 / time_ms`, the same formula as CoreMark's
  `Iterations/Sec` line.
