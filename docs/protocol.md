# PixelCharm BLE protocol, version 1

How the phone app and the keychain talk over Bluetooth Low Energy. The firmware (Phase 2.3–2.4) and the app (2.7) both implement this page, and both are tested against the same examples in [`protocol-test-vectors.json`](protocol-test-vectors.json).

Status: designed in Phase 2.2. **Implemented in the firmware:** everything on this page: advertising, Device Information, Battery, INFO, LIST, SET_ACTIVE (2.3), uploads, DELETE and ABORT (2.4), pairing (2.9). [`tools/ble_client.py`](../tools/ble_client.py) talks to the device from a computer, including uploads, and can make an upload fail on purpose (`--fault`) to test the error paths.

## Roles

| | BLE role | Does |
|---|---|---|
| Phone app | Central (client) | Scans, connects, sends commands and files |
| PixelCharm | Peripheral (server) | Advertises as `PixelCharm`, answers commands, stores files |

## Services

| Service | UUID | Characteristic | UUID | Properties |
|---|---|---|---|---|
| Device Information | `0x180A` | Manufacturer Name | `0x2A29` | read: `PixelCharm` |
| | | Model Number | `0x2A24` | read: `DevKit` (prototype) |
| | | Firmware Revision | `0x2A26` | read: e.g. `0.2.0` |
| Battery | `0x180F` | Battery Level | `0x2A19` | read, notify: 0–100 (fixed until Phase 4 measures the battery) |
| **PixelCharm** | `a8cf0001-90ff-4289-a952-96f6af47e3b5` | **Control** | `a8cf0002-90ff-4289-a952-96f6af47e3b5` | write (with response) |
| | | **Data** | `a8cf0003-90ff-4289-a952-96f6af47e3b5` | write without response |
| | | **Status** | `a8cf0004-90ff-4289-a952-96f6af47e3b5` | notify |

- **Control** carries commands. They are small and must not get lost, so they are written *with response*.
- **Data** carries file pieces. They are written *without response*, which is much faster; the whole file is checked once at the end with a CRC32.
- **Status** is how the device answers: replies to commands and progress events, as notifications. The app subscribes to it right after connecting.

The app asks for an **MTU of 247** right after connecting. Every message on this page fits in one write at that MTU; control messages need at least 64.

### Pairing

Every characteristic of the PixelCharm service needs a link that is **encrypted with a key from passkey pairing** (NimBLE's `_ENC` + `_AUTHEN` permissions). Device Information and Battery stay open.

- **Method:** LE Secure Connections (the key is worked out with ECDH, never sent), bonding, MITM protection. The device says it has a display and no keyboard (`DisplayOnly`), so with a phone this is **passkey entry**: the device shows six digits, the phone's owner types them in.
- **When a new phone may pair:** only while the pairing window is open. Holding A + B for 3 s opens it for 30 s, with a fresh random passkey on the screen (from the hardware random number generator, without modulo bias). When a phone asks for the passkey the countdown starts again from 60 s, so there is time to type it. One phone per window: the window closes when it has paired.
- **Outside the window** a new phone that tries to pair is disconnected at once, and the screen says how to open the window. A pairing without a passkey ("just works") is never kept.
- **Paired phones** are remembered in NVS (also after a restart) and connect without a passkey. NimBLE keeps up to 3; a fourth pushes out the oldest.
- **Forgetting:** holding B alone for 10 s deletes every bond. The phones still remember the device, so they have to forget it too (Android: Settings → Bluetooth → PixelCharm → Unpair) before they can pair again.

How a phone gets there: right after connecting it subscribes to Status, and the device asks it to pair (a security request). A write to Control or Data before that is refused by BLE itself with *insufficient authentication*, which also makes Android show its pairing dialog. That is the first lock. The second is in the device's own code: a command that still arrives over a link that isn't passkey-paired gets **NOT_ALLOWED** with the command's opcode and request id, and file pieces from such a link are dropped. Nothing else is sent to an unpaired phone, not even events.

## Byte order and types

All numbers are **little-endian**. `u8`, `u16`, `u32` are unsigned integers of 1, 2 and 4 bytes. A **string** is `u8 length` followed by that many bytes of ASCII (the device's fonts have no other letters; the app turns `ç` into `c` before sending).

**Theme ids** are the file names without their extension: lowercase `a-z`, `0-9` and `_`, 1–24 characters (for example `02_luffy`). The built-in themes are `face` and `dice`.

## Messages

### Commands (app → Control)

```
+----------+------------+------------------+
| opcode   | request id | arguments...     |
| u8       | u8         | depends on the   |
|          |            | opcode           |
+----------+------------+------------------+
```

The **request id** is chosen by the app (0–255, usually counting up) and is copied into the reply, so the app knows which question an answer belongs to.

### Replies (Status → app)

```
+--------------+------------+--------+------------------+
| opcode|0x80  | request id | result | reply data...    |
| u8           | u8         | u8     | only when OK     |
+--------------+------------+--------+------------------+
```

The reply's opcode is the command's opcode with the top bit set (`0x01` → `0x81`).

Everything on Status starts with a byte that says what it is: **`0x81`–`0xDF` is a reply, `0xE0`–`0xEF` is an event.** Events have the top bit set too, so check the range, not just the bit.

### Events (Status → app, not asked for)

```
+--------------+---------+-------------+
| event code   | 0x00    | event data  |
| u8 (0xE0–EF) |         |             |
+--------------+---------+-------------+
```

### File pieces (app → Data)

```
+-----------+--------------------------------+
| offset    | bytes of the file              |
| u32       | up to MTU − 3 − 4 = 240 bytes  |
+-----------+--------------------------------+
```

The offset says where in the file the piece goes. Pieces must arrive in order: a piece whose offset isn't exactly the number of bytes received so far ends the upload at once, with an `UPLOAD_FAILED` event saying `OUT_OF_ORDER`. Pieces that arrive when no upload is running are ignored.

## Commands

| Opcode | Name | Arguments | Reply data (when OK) |
|---|---|---|---|
| `0x01` | **INFO** | — | `u8` protocol version (1) · `string` firmware version · `u32` free bytes · `u32` total bytes · `u8` theme count · `string` active theme id |
| `0x02` | **LIST** | `u8` first index | `u8` total · `u8` first index · `u8` entries in this reply · entries: `u8` type · `string` id · `string` name |
| `0x03` | **BEGIN** | `u8` file type · `u32` size · `u32` CRC32 · `string` id · `string` name | `u16` largest piece the device accepts |
| `0x04` | **END** | — | — |
| `0x05` | **SET_ACTIVE** | `string` id | — |
| `0x06` | **DELETE** | `string` id | — |
| `0x07` | **ABORT** | — | — |

**Theme types** (in LIST): `0` face · `1` d20 · `2` picture (JPEG) · `3` GIF.
**File types** (in BEGIN): `2` picture (JPEG, 240×240) · `3` GIF (240×240) · `4` thumbnail (JPEG, 64×64) for the theme with the same id.
**Names** (in BEGIN) are what the menu shows: up to 24 printable ASCII characters. An empty name means "use the id". A thumbnail's name is ignored.

LIST answers as many entries as fit in one notification. If `first + entries < total`, the app asks again with `first + entries`.

## Results

| Code | Name | When |
|---|---|---|
| `0x00` | OK | |
| `0x01` | UNKNOWN_COMMAND | Opcode not in the table |
| `0x02` | BAD_REQUEST | Too short or too long, bad id, bad name, unknown file type, size 0 |
| `0x03` | BUSY | BEGIN while another upload is running |
| `0x04` | NO_SPACE | BEGIN for a file bigger than the free space (minus a 16 KB reserve), or a GIF over 1.5 MB |
| `0x05` | NOT_FOUND | SET_ACTIVE or DELETE of an id that doesn't exist |
| `0x06` | CRC_MISMATCH | END: the received bytes don't match the CRC32 from BEGIN |
| `0x07` | SIZE_MISMATCH | END before all bytes arrived; or (in `UPLOAD_FAILED`) more bytes than BEGIN announced |
| `0x08` | OUT_OF_ORDER | In `UPLOAD_FAILED`: a file piece with an unexpected offset |
| `0x09` | NOT_ALLOWED | BEGIN or DELETE with the id `face` or `dice`; any command over a link that is not passkey-paired (2.9) |
| `0x0A` | NO_UPLOAD | END or ABORT without a running upload (none was begun, or it already failed) |
| `0x0B` | STORAGE_ERROR | The flash couldn't be written (reply to BEGIN or END, or in `UPLOAD_FAILED`) |

## Events

| Code | Name | Data | When |
|---|---|---|---|
| `0xE1` | PROGRESS | `u32` bytes received | During an upload, every 4,096 bytes and at the last byte |
| `0xE2` | ACTIVE_CHANGED | `string` id | The theme on the device changed, for example with its own buttons |
| `0xE3` | UPLOAD_FAILED | `u8` result | A file piece ended the upload (`OUT_OF_ORDER`, `SIZE_MISMATCH`, `STORAGE_ERROR`). The device has already deleted the temporary file; the app stops sending and doesn't send END |

## Uploading a theme

```
App                                   PixelCharm
 │ ── BEGIN (type, size, crc, id) ──▶  │  room? id ok? → open /themes/.upload.tmp
 │ ◀── BEGIN reply OK (max piece) ──── │
 │ ── piece @0 ──────────────────────▶ │  write to the temporary file
 │ ── piece @240 ────────────────────▶ │
 │ ◀── PROGRESS 4096 ───────────────── │  every 4 KB, once those bytes are on the flash
 │        ...                          │
 │ ◀── PROGRESS (size) ─────────────── │  the last byte is stored
 │ ── END ───────────────────────────▶ │  size ok? CRC32 ok?
 │                                     │  rename .upload.tmp → /themes/<id>.jpg, update index.json
 │ ◀── END reply OK ────────────────── │
 │ ── SET_ACTIVE (id) ───────────────▶ │  show it
 │ ◀── SET_ACTIVE reply OK ─────────── │
```

- **Flow control.** The app never runs more than **8 KB ahead** of the last PROGRESS. If it does, it waits. This keeps a fast phone from overrunning the flash writes and the BLE buffers. The device keeps up to 48 pieces waiting (about 11 KB), so 8 KB ahead always fits. After the last piece the app waits for the PROGRESS that equals the size, then sends END.
- **Speed.** Measured from a Windows laptop: a 1 MB GIF took 23 seconds (43 KB/s); a 10 KB picture takes under half a second.
- **One file at a time.** A theme with a thumbnail is two uploads: the thumbnail (type 4) first, then the picture. The picture's END adds the theme to `index.json`.
- **Same id again** replaces the old file, but only after the new one passed its CRC. Until then the old one is untouched.
- **Making it active** is a separate command, so the app decides. The app makes a new theme active right after uploading it.

## What happens when something goes wrong

| Situation | Device | App |
|---|---|---|
| The connection drops during an upload | Deletes `.upload.tmp`, forgets the upload. The old theme with that id, if any, is untouched | Shows "Bağlantı koptu", offers to retry from the start |
| The CRC doesn't match | Deletes the temporary file, replies `CRC_MISMATCH` | Retries once, then shows an error |
| Not enough room | Replies `NO_SPACE` to BEGIN, before any byte is sent | Shows "Yer yok, bir tema silmek ister misin?" |
| The power goes off during an upload | At the next start, deletes a leftover `.upload.tmp` | — |
| The active theme gets deleted | Switches to `face` and sends ACTIVE_CHANGED | Updates its screen |
| A piece is lost (write without response under pressure) | The next offset doesn't match: drops the upload and sends `UPLOAD_FAILED` with `OUT_OF_ORDER` | Stops sending, retries the upload |
| The app sends BEGIN twice | Replies `BUSY` to the second one | Sends ABORT first if it really wants to start over |

## Checksums

**CRC32** as in zip and PNG: polynomial `0xEDB88320` (reflected), start value `0xFFFFFFFF`, final XOR `0xFFFFFFFF`. The bytes `123456789` give `0xCBF43926`. Python's `zlib.crc32` computes exactly this.

## Test vectors

[`protocol-test-vectors.json`](protocol-test-vectors.json) lists messages as fields and as the exact bytes (hex) they become, plus CRC32 examples. It is made by [`tools/make_protocol_vectors.py`](../tools/make_protocol_vectors.py), a small reference encoder. The firmware's and the app's tests must turn the same fields into the same bytes, and the same bytes back into the same fields. The firmware's side: [`firmware/test/test_protocol`](../firmware/test/test_protocol/test_protocol.cpp), run with `pio test -e native`. The app's side: [`app/src/protocol/__tests__`](../app/src/protocol/__tests__/protocol.test.ts), run with `npm test` in `app/`.
