"""Talks to PixelCharm over Bluetooth from the computer, using the protocol in docs/protocol.md.

    python tools/ble_client.py info             protocol version, firmware, free space, active theme
    python tools/ble_client.py list             every theme on the device
    python tools/ble_client.py set 02_luffy     show that theme

Needs bleak (pip install bleak) and a Bluetooth adapter. Lets us test the firmware before the phone app exists.
"""
import argparse
import asyncio
import struct
import sys

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakError

NAME = "PixelCharm"
SERVICE = "a8cf0001-90ff-4289-a952-96f6af47e3b5"
CONTROL = "a8cf0002-90ff-4289-a952-96f6af47e3b5"
STATUS = "a8cf0004-90ff-4289-a952-96f6af47e3b5"
BATTERY_LEVEL = "00002a19-0000-1000-8000-00805f9b34fb"
FIRMWARE_REVISION = "00002a26-0000-1000-8000-00805f9b34fb"

OPCODES = {"INFO": 0x01, "LIST": 0x02, "SET_ACTIVE": 0x05}
RESULTS = {0x00: "OK", 0x01: "UNKNOWN_COMMAND", 0x02: "BAD_REQUEST", 0x03: "BUSY", 0x04: "NO_SPACE", 0x05: "NOT_FOUND",
           0x06: "CRC_MISMATCH", 0x07: "SIZE_MISMATCH", 0x08: "OUT_OF_ORDER", 0x09: "NOT_ALLOWED", 0x0A: "NO_UPLOAD",
           0x0B: "STORAGE_ERROR"}
THEME_TYPES = {0: "yuz", 1: "zar", 2: "resim", 3: "GIF"}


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

    def on_status(self, _, data: bytearray):
        # Replies are 0x81-0x87 (opcode + 0x80), events 0xE0-0xEF. Both have the top bit set, so check the range.
        if 0x80 <= data[0] < 0xE0:
            self.replies.put_nowait(bytes(data))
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
    parser.add_argument("command", choices=["info", "list", "set"])
    parser.add_argument("theme_id", nargs="?")
    args = parser.parse_args()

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
            if not args.theme_id:
                sys.exit("Hangi tema? Ornek: python tools/ble_client.py set 02_luffy_pfp")
            result, _ = await device.command("SET_ACTIVE", string(args.theme_id))
            print(f"SET_ACTIVE {args.theme_id} -> {result}")

        await asyncio.sleep(0.3)  # let late events arrive
        for event in device.events:
            if event[0] == 0xE2:
                print(f"Olay: aktif tema degisti -> {Reader(event[2:]).string()}")


if __name__ == "__main__":
    asyncio.run(main())
