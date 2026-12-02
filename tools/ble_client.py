"""Talks to PixelCharm over Bluetooth from the computer, using the protocol in docs/protocol.md.

    python tools/ble_client.py info                   protocol version, firmware, free space, active theme
    python tools/ble_client.py list                   every theme on the device
    python tools/ble_client.py set 02_luffy           show that theme
    python tools/ble_client.py upload photo.jpg       make it 240x240, send it with its thumbnail, show it
    python tools/ble_client.py upload cat.gif --id kedi --name "Kedi"
    python tools/ble_client.py delete kedi            remove a theme

upload takes any picture or animated GIF and prepares it the way tools/prepare_images.py does (that needs
Pillow: pip install pillow). The id is made from the file name unless --id gives one.

--fault makes an upload go wrong on purpose, to see that the device handles it (docs/protocol.md,
"What happens when something goes wrong"):
    crc         BEGIN announces a wrong CRC32         -> END says CRC_MISMATCH, nothing is saved
    gap         one piece is skipped                  -> END says OUT_OF_ORDER, nothing is saved
    disconnect  the connection is cut halfway         -> the device deletes the half file by itself
    abort       ABORT is sent halfway                 -> the device deletes the half file

Needs bleak (pip install bleak) and a Bluetooth adapter. Lets us test the firmware before the phone app exists.
"""
import argparse
import asyncio
import io
import re
import struct
import sys
import tempfile
import time
import zlib
from pathlib import Path

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakError

NAME = "PixelCharm"
SERVICE = "a8cf0001-90ff-4289-a952-96f6af47e3b5"
CONTROL = "a8cf0002-90ff-4289-a952-96f6af47e3b5"
DATA = "a8cf0003-90ff-4289-a952-96f6af47e3b5"
STATUS = "a8cf0004-90ff-4289-a952-96f6af47e3b5"
BATTERY_LEVEL = "00002a19-0000-1000-8000-00805f9b34fb"
FIRMWARE_REVISION = "00002a26-0000-1000-8000-00805f9b34fb"

OPCODES = {"INFO": 0x01, "LIST": 0x02, "BEGIN": 0x03, "END": 0x04, "SET_ACTIVE": 0x05, "DELETE": 0x06, "ABORT": 0x07}
RESULTS = {0x00: "OK", 0x01: "UNKNOWN_COMMAND", 0x02: "BAD_REQUEST", 0x03: "BUSY", 0x04: "NO_SPACE", 0x05: "NOT_FOUND",
           0x06: "CRC_MISMATCH", 0x07: "SIZE_MISMATCH", 0x08: "OUT_OF_ORDER", 0x09: "NOT_ALLOWED", 0x0A: "NO_UPLOAD",
           0x0B: "STORAGE_ERROR"}
THEME_TYPES = {0: "yuz", 1: "zar", 2: "resim", 3: "GIF"}
FILE_PICTURE, FILE_GIF, FILE_THUMBNAIL = 2, 3, 4
EVENT_PROGRESS, EVENT_ACTIVE_CHANGED, EVENT_UPLOAD_FAILED = 0xE1, 0xE2, 0xE3
WINDOW = 8 * 1024  # never more than this many bytes ahead of the last PROGRESS (flow control)


class Reader:
    """Reads a message front to back, the same way firmware/src/ble/protocol.h does."""

    def __init__(self, data):
        self.data, self.position = data, 0

    def take(self, fmt):
        value = struct.unpack_from("<" + fmt, self.data, self.position)[0]
        self.position += struct.calcsize(fmt)
        return value

    def string(self):
        length = self.take("B")
        text = self.data[self.position:self.position + length].decode("ascii")
        self.position += length
        return text


def string(text):
    data = text.encode("ascii")
    return bytes([len(data)]) + data


class Device:
    """One connection: sends commands on Control and waits for the reply with the same request id on Status."""

    def __init__(self, client):
        self.client, self.next_id, self.replies, self.events = client, 1, asyncio.Queue(), []
        self.progress, self.progress_changed = 0, asyncio.Event()
        self.failed = None  # set by an UPLOAD_FAILED event: the device dropped the upload

    def on_status(self, _, data: bytearray):
        # Replies are 0x81-0x87 (opcode + 0x80), events 0xE0-0xEF. Both have the top bit set, so check the range.
        if 0x80 <= data[0] < 0xE0:
            self.replies.put_nowait(bytes(data))
        elif data[0] == EVENT_PROGRESS:
            self.progress = Reader(bytes(data[2:])).take("I")
            self.progress_changed.set()
        elif data[0] == EVENT_UPLOAD_FAILED:
            self.failed = RESULTS.get(data[2], f"0x{data[2]:02x}")
            self.progress_changed.set()  # wake up a wait_for_progress: no more PROGRESS will come
        else:
            self.events.append(bytes(data))

    async def command(self, name, arguments=b"", timeout=5):
        request_id = self.next_id
        self.next_id = (self.next_id + 1) % 256
        await self.client.write_gatt_char(CONTROL, bytes([OPCODES[name], request_id]) + arguments, response=True)
        while True:
            reply = await asyncio.wait_for(self.replies.get(), timeout)
            if reply[1] == request_id:
                result = RESULTS.get(reply[2], f"0x{reply[2]:02x}")
                return result, Reader(reply[3:])

    async def wait_for_progress(self, needed):
        """Flow control: wait until the device has stored enough that the next piece is inside the window."""
        while self.progress < needed and self.failed is None:
            self.progress_changed.clear()
            try:
                await asyncio.wait_for(self.progress_changed.wait(), 5)
            except asyncio.TimeoutError:
                sys.exit(f"\nCihaz 5 sn'dir ilerleme bildirmedi (son: {self.progress} bayt)")

    async def upload(self, data, file_type, theme_id, name="", fault=None):
        """BEGIN, the pieces on Data, END. Returns END's result (or BEGIN's, if BEGIN already failed)."""
        crc = zlib.crc32(data)
        if fault == "crc":
            crc ^= 1  # one bit off: the device must notice
        result, reply = await self.command(
            "BEGIN", bytes([file_type]) + struct.pack("<II", len(data), crc) + string(theme_id) + string(name))
        if result != "OK":
            return result
        piece = min(reply.take("H"), self.client.mtu_size - 3 - 4)
        self.progress, self.failed = 0, None
        offset, number, started = 0, 0, time.monotonic()
        while offset < len(data):
            if self.failed:
                print(f"\nCihaz yuklemeyi durdurdu (UPLOAD_FAILED), {offset}/{len(data)} baytta")
                return self.failed
            chunk = data[offset:offset + piece]
            if fault in ("disconnect", "abort") and offset >= len(data) // 2:
                print(f"\n[--fault {fault}] {offset}/{len(data)} baytta kesiliyor")
                if fault == "abort":
                    abort_result, _ = await self.command("ABORT")
                    return f"ABORT -> {abort_result}"
                await self.client.disconnect()
                return "baglanti kesildi"
            await self.wait_for_progress(offset + len(chunk) - WINDOW)
            if not (fault == "gap" and number == 3):  # --fault gap: the 4th piece never leaves
                await self.client.write_gatt_char(DATA, struct.pack("<I", offset) + chunk, response=False)
            offset += len(chunk)
            number += 1
            print(f"\r  {offset * 100 // len(data):3d}%  {offset}/{len(data)} bayt", end="", flush=True)
        await self.wait_for_progress(len(data))  # the last PROGRESS: every byte is on the flash
        if self.failed:
            print(f"\nCihaz yuklemeyi durdurdu (UPLOAD_FAILED)")
            return self.failed
        result, _ = await self.command("END", timeout=15)
        seconds = time.monotonic() - started
        print(f"  ({seconds:.1f} sn, {len(data) / 1024 / seconds:.1f} KB/s, {number} parca x {piece} bayt)")
        return result


def theme_id_from(path):
    """"Kedi Fotoğrafı.jpg" -> "kedi_fotografi": lowercase a-z, 0-9 and _, at most 24 characters."""
    from prepare_images import ascii_text
    return re.sub(r"[^a-z0-9]+", "_", ascii_text(path.stem).lower()).strip("_")[:24] or "resim"


def prepare(path):
    """Any picture -> (file type, 240x240 bytes, 64x64 thumbnail bytes), the same way prepare_images.py does it."""
    from PIL import Image
    from prepare_images import fit, save_gif, save_thumbnail

    with Image.open(path) as image:
        animated = getattr(image, "is_animated", False)
        if not animated:
            picture = fit(image)
    if animated:
        with tempfile.TemporaryDirectory() as folder:
            target, first_frame = save_gif(path, 0, Path(folder))
            data, file_type, picture = target.read_bytes(), FILE_GIF, first_frame
    else:
        buffer = io.BytesIO()
        # Baseline JPEG with full colour detail, like prepare_images.py: the board's decoder needs baseline
        picture.save(buffer, "JPEG", quality=90, subsampling=0, progressive=False, optimize=True)
        data, file_type = buffer.getvalue(), FILE_PICTURE
    thumbnail = io.BytesIO()
    save_thumbnail(picture, thumbnail)
    return file_type, data, thumbnail.getvalue()


async def find_device():
    print(f"'{NAME}' araniyor...")
    try:
        device = await BleakScanner.find_device_by_filter(lambda d, ad: SERVICE in ad.service_uuids or d.name == NAME,
                                                          timeout=10)
    except BleakError as error:
        sys.exit(f"Bilgisayarin Bluetooth'u kullanilamiyor ({error}). Ayarlar > Bluetooth'tan acik mi?")
    if device is None:
        sys.exit("Bulunamadi. Kart acik mi, telefonda nRF Connect'e bagli mi? (Ayni anda tek baglanti olur.)")
    return device


async def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["info", "list", "set", "upload", "delete"])
    parser.add_argument("target", nargs="?", help="theme id (set, delete) or a picture file (upload)")
    parser.add_argument("--id", help="upload: the theme id (default: made from the file name)")
    parser.add_argument("--name", help="upload: the name in the menu (default: made from the file name)")
    parser.add_argument("--no-show", action="store_true", help="upload: don't make it the active theme")
    parser.add_argument("--fault", choices=["crc", "gap", "disconnect", "abort"], help="upload: go wrong on purpose")
    args = parser.parse_args()
    if args.command != "info" and args.command != "list" and not args.target:
        sys.exit(f"'{args.command}' neyle? python tools/ble_client.py --help")

    if args.command == "upload":
        path = Path(args.target)
        if not path.is_file():
            sys.exit(f"Dosya yok: {path}")
        from prepare_images import ascii_text, display_name
        file_type, data, thumbnail = prepare(path)
        theme_id = args.id or theme_id_from(path)
        name = ascii_text(args.name)[:24] if args.name else display_name(path)
        kind = "GIF" if file_type == FILE_GIF else "JPEG"
        print(f"Hazir: {kind} {len(data) / 1024:.1f} KB + kucuk resim {len(thumbnail) / 1024:.1f} KB, "
              f"id '{theme_id}', ad '{name}'")

    found = await find_device()
    async with BleakClient(found) as client:
        print(f"Baglandi: {found.address}, MTU {client.mtu_size}")
        device = Device(client)
        await client.start_notify(STATUS, device.on_status)

        if args.command == "info":
            firmware = (await client.read_gatt_char(FIRMWARE_REVISION)).decode()
            battery = (await client.read_gatt_char(BATTERY_LEVEL))[0]
            result, reply = await device.command("INFO")
            print(f"Firmware (Device Information): {firmware}, pil %{battery}")
            if result == "OK":
                print(f"Protokol {reply.take('B')}, firmware {reply.string()}, bos {reply.take('I') // 1024} KB "
                      f"/ {reply.take('I') // 1024} KB, {reply.take('B')} tema, aktif: {reply.string()}")
            else:
                print(f"INFO -> {result}")

        elif args.command == "list":
            first, total = 0, None
            while total is None or first < total:
                result, reply = await device.command("LIST", bytes([first]))
                if result != "OK":
                    sys.exit(f"LIST -> {result}")
                total, start, count = reply.take("B"), reply.take("B"), reply.take("B")
                for i in range(count):
                    kind, theme_id, name = reply.take("B"), reply.string(), reply.string()
                    print(f"{start + i + 1:>2}. {theme_id:<24} {THEME_TYPES.get(kind, kind):<6} {name}")
                first = start + count
                if count == 0:
                    break

        elif args.command == "set":
            result, _ = await device.command("SET_ACTIVE", string(args.target))
            print(f"SET_ACTIVE {args.target} -> {result}")

        elif args.command == "delete":
            result, _ = await device.command("DELETE", string(args.target))
            print(f"DELETE {args.target} -> {result}")

        elif args.command == "upload":
            # The thumbnail first, then the picture: the picture's END adds the theme to the menu
            print("Kucuk resim gonderiliyor:")
            result = await device.upload(thumbnail, FILE_THUMBNAIL, theme_id)
            print(f"  -> {result}")
            if result != "OK":
                sys.exit(1)
            print(f"{kind} gonderiliyor:")
            result = await device.upload(data, file_type, theme_id, name, args.fault)
            print(f"  -> {result}")
            if result == "OK" and not args.no_show:
                result, _ = await device.command("SET_ACTIVE", string(theme_id))
                print(f"SET_ACTIVE {theme_id} -> {result}")

        if client.is_connected:
            await asyncio.sleep(0.3)  # let late events arrive
        for event in device.events:
            if event[0] == EVENT_ACTIVE_CHANGED:
                print(f"Olay: aktif tema degisti -> {Reader(event[2:]).string()}")


if __name__ == "__main__":
    asyncio.run(main())
