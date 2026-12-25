# Test screens

One test pattern: the Philips PM5544 circle pattern as used by the
Australian Broadcasting Commission (ABC) in the early 1980s. It has `ABC` in
the top black box and `TELEVISION` in the bottom black box. The 4:3 pattern
is drawn at 768 x 576 from the Wikimedia Commons PM5544 SVG, with the station
text added. The outer checker border is cropped off, then the pattern is
rotated 90 degrees clockwise and scaled to fill the 240 x 320 portrait
screen. This folder is in git so the Pages workflow can build the firmware
image.

Show it on the emulated LCD from the fork root:
`python3 scripts/show-es3c28p-screen.py --port 5556 test-screens/01-abc-pm5544-australia-1981.png`.

| Image | Pattern type | Source |
|---|---|---|
| `01-abc-pm5544-australia-1981.png` | ABC (Australia) PM5544, 1981 | [Wikimedia PM5544 SVG](https://commons.wikimedia.org/wiki/File:Philips_PM5544.svg), [ABC 1981 reference](https://archive.org/details/ABCtest81) |
