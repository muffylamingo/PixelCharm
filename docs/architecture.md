# Architecture

How PixelCharm is put together as of Phase 2 (v0.2.0): the keychain's firmware, the phone app, and how they talk.
The bytes on the wire are in [`protocol.md`](protocol.md); this page is the map around them.

```
┌──────────────── Phone: Expo / React Native, TypeScript ────────────────┐
│ src/app/        screens (tabs): Cihaz · Temalar · Cihazdakiler         │
│ src/state/      DeviceContext: the connection, the theme list, the     │
│                 active theme, shared by every tab                      │
│ src/ble/        client.ts: commands, replies, uploads with flow control│
│                 pixelcharm.ts: scan, connect (react-native-ble-plx)    │
│ src/protocol/   the bytes of protocol.md, plain TypeScript (Jest)      │
└───────────────────────────────────┬────────────────────────────────────┘
                                    │ BLE: paired with a passkey, encrypted
┌───────────────────────────────────┴────────────────────────────────────┐
│ Keychain: ESP32-S3, C++ / PlatformIO / Arduino                         │
│ ble/      ble_link.h: NimBLE server, pairing, a queue to the main loop │
│           protocol.h: the bytes of protocol.md, plain C++ (Unity)      │
│ app/      app.h: state machine, buttons, runs the phone's commands     │
│           remote_control.h, file_upload.h, menu, pairing screen       │
│ themes/   face, d20, JPEG and GIF themes, the theme list on LittleFS   │
│ display/  LovyanGFX: ST7789 240×240     input/  touch buttons A and B  │
└────────────────────────────────────────────────────────────────────────┘
```

## The keychain

### Two tasks, one queue

The firmware runs in two FreeRTOS tasks:

- **`loop()`**, the Arduino main loop: buttons, drawing (every frame goes into a 240×240 sprite in RAM, then to the display in one go), the themes, the flash.
- **NimBLE's task**: Bluetooth. Its callbacks (`onWrite`, `onConnect`, `onAuthenticationComplete`…) never touch the screen or the flash. They put what arrived on **one queue** (48 packets) and leave flags in atomic variables; `loop()` takes it from there.

Commands, file pieces and "the phone left" share the same queue, so they are handled in the order they happened.

### States

```
BOOT ──▶ THEME ◀──▶ MENU ──▶ TEST
           ▲                   │
           └───────────────────┘
PAIRING: from any of them (A + B held 3 s), back to the theme when it is over
```

| Touch | What it does |
|---|---|
| A short / long | Next theme / open or close the menu |
| B short | The theme's action (roll the die, make the face smile); in the menu, open the square |
| A + B held 3 s | Pairing window: 30 s, a six-digit passkey on the screen |
| B held 10 s | Forget every paired phone |

### Storage

| Where | What |
|---|---|
| LittleFS (3.9 MB of the flash) | `/themes/<id>.jpg` or `.gif` (240×240), menu thumbnails (64×64), `/themes/index.json` (the list) |
| NVS (a small key–value area of the flash) | The active theme, the brightness, the paired phones' keys (NimBLE) |

The face and the d20 are drawn by code and are always there.

### Receiving a theme

1. **BEGIN** (type, size, CRC32, id, name): the keychain checks the id and the free space and opens `/themes/.upload.tmp`.
2. **Pieces** on the Data characteristic, written without response (fast). Each starts with its offset. They are written to the flash in 4 KB blocks, and after each block the keychain sends **PROGRESS**.
3. The phone never gets more than 8 KB ahead of the last PROGRESS (**flow control**), so the queue and the flash keep up.
4. **END**: size and CRC32 must match; only then is the temporary file renamed and `index.json` rewritten (also through a temporary file). A failed or interrupted upload leaves nothing behind. A wrong piece stops it at once with **UPLOAD_FAILED**.

### Security

LE Secure Connections with bonding and MITM protection; the keychain has a display and no keyboard, so a phone pairs by **typing the passkey** the keychain shows. A new phone can only pair while the window is open. Two locks: the PixelCharm characteristics need a passkey-paired link (BLE refuses anyone else), and a command that still arrives over another link gets NOT_ALLOWED. Details in [`protocol.md`](protocol.md#pairing).

## The phone app

- **UI = f(state):** what a screen shows is computed from the connection state in `DeviceContext`. There is no "device" screen to navigate to and back from, so a dropped connection can't leave the app on a wrong screen.
- **Requests and replies:** every command carries a request id (1–255); `client.ts` keeps the waiting ones in a map and matches each reply by its id, with a timeout. Events (ACTIVE_CHANGED, PROGRESS, UPLOAD_FAILED) go to listeners (observer pattern).
- **Layers:** `src/protocol/` only knows bytes and has no Bluetooth in it, so it is tested without a phone; `src/ble/` only moves bytes; the screens never touch react-native-ble-plx directly.
- **Pairing:** the app has no pairing code of its own. Android shows its passkey dialog when the keychain asks for security, and the first INFO waits up to 60 s for it.

## One protocol, two languages

The protocol is written down once ([`protocol.md`](protocol.md)) and turned into examples by [`tools/make_protocol_vectors.py`](../tools/make_protocol_vectors.py): fields and the exact bytes they become, plus writes the keychain must refuse. The firmware (C++, Unity, `pio test -e native`) and the app (TypeScript, Jest) are both tested against that one file (contract testing): each must write the same bytes and read back the same fields.

## CI

[GitHub Actions](../.github/workflows/ci.yml) on every push and pull request, two jobs side by side:

- **Firmware:** the test vectors must be what the script makes today, the native unit tests, a build for the board and for Wokwi; the board's `.bin` files are kept as a download.
- **App:** `npm ci`, the TypeScript check, the Jest tests.

The parts that need hardware (Bluetooth, the flash, the screen) are tested on the keychain itself: [`tools/ble_client.py`](../tools/ble_client.py) can make an upload fail on purpose (`--fault`), and the phone app was tried against the real keychain.
