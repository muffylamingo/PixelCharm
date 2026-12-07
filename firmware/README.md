# Firmware

ESP32-S3 firmware for PixelCharm: C++ with the Arduino framework on PlatformIO, drawing with [LovyanGFX](https://github.com/lovyan03/LovyanGFX).

## Build and upload

Open this folder in VS Code with the PlatformIO extension.

| Environment | For |
|---|---|
| `devkit` (default) | The real prototype: ESP32-S3-DevKitC-1 N16R8 + 1.3" ST7789, touch buttons |
| `wokwi` | The Wokwi simulator: same pins, a 2.8" ILI9341 display and push buttons |
| `native` | Unit tests on the computer, no board (see [Tests](#tests)) |

- **Upload** puts the program on the board. Use the board's **COM/UART** USB port.
- **Upload Filesystem Image** (PlatformIO → *Platform*) copies `data/` onto the board's LittleFS disk. Make `data/` with [`tools/prepare_images.py`](../tools/prepare_images.py). Uploading one doesn't erase the other.

The flash layout is in [`partitions_8mb.csv`](partitions_8mb.csv): two 2 MB app slots (room for over-the-air updates later) and a 3.9 MB LittleFS disk, sized for 8 MB so it also fits the smaller board planned for the keychain.

## How the code is organised

```
src/
├── main.cpp           setup() and loop(): just runs the App
├── board_devkit.h     every pin in one place
├── app/               app.h: the state machine (BOOT -> THEME <-> MENU -> TEST)
│                      menu.h, settings.h (NVS), test_screen.h, pairing_screen.h (the passkey),
│                      remote_control.h (answers the phone), file_upload.h (receives files)
├── themes/            theme.h: the interface every theme implements
│                      face.h, dice.h, picture.h (JPEG + GIF), catalog.h (reads /themes/index.json),
│                      theme_files.h (writes it)
├── ble/               ble_link.h: the Bluetooth server (NimBLE), pairing and bonding
│                      protocol.h: the message format of docs/protocol.md, plain C++ (unit tested)
├── input/             button.h: debounce, short and long presses, push or touch
└── display/           lgfx_config.h: which display and how it is wired
test/
└── test_protocol/     unit tests for ble/protocol.h
```

Every frame is drawn into a 240×240 sprite in RAM and sent to the display in one go, so nothing flickers. Each theme implements `enter`, `frame`, `action`, `leave` and `drawIcon`; the app never needs to know which kind of theme is on screen.

## Libraries

All pinned in [`platformio.ini`](platformio.ini): LovyanGFX 1.2.32, [JPEGDEC](https://github.com/bitbank2/JPEGDEC) 1.8.4, [AnimatedGIF](https://github.com/bitbank2/AnimatedGIF) 2.2.3, [ArduinoJson](https://arduinojson.org/) 7.4.3, [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) 2.5.2, on `espressif32 @ 8.0.0` (Arduino-ESP32 3.3.12).

## Tests

```powershell
pio test -e native
```

Runs [`test/test_protocol`](test/test_protocol/test_protocol.cpp) on the computer with [Unity](https://github.com/ThrowTheSwitch/Unity), in a few seconds and without the board. It checks `ble/protocol.h` against [`docs/protocol-test-vectors.json`](../docs/protocol-test-vectors.json): every example message must come out of the `Writer` byte for byte, read back through the `Reader` into the same fields, and the CRC32 must match. The phone app's tests use the same file.

Needs a C++ compiler for the computer. On Windows: `winget install BrechtSanders.WinLibs.POSIX.UCRT` (GCC with MinGW-w64), then open a new terminal.

On GitHub, [CI](../.github/workflows/ci.yml) runs these tests and builds the `devkit` and `wokwi` firmware on every push; the board's `.bin` files are kept as a download on each run. It also checks that `docs/protocol-test-vectors.json` is what `tools/make_protocol_vectors.py` makes today.

The parts that need the board (Bluetooth, LittleFS, the screen) are tested on the board itself, with [`tools/ble_client.py`](../tools/ble_client.py) and its `--fault` options.

## Serial commands

At 115200 baud you can drive the board from the computer: `a`/`b` tap A/B, `A` holds A, `t` runs the d20 fairness test, `s` sends a screenshot, `m` prints free memory, `e` opens the pairing window (like A + B held), `f` forgets every paired phone (like B held 10 s). The full list is in [`tools/README.md`](../tools/README.md).
