"""Writes docs/protocol-test-vectors.json: example messages of the BLE protocol as fields and as exact bytes.

    python tools/make_protocol_vectors.py

This is a small reference encoder for docs/protocol.md. The firmware's tests (C++) and the app's tests
(TypeScript) must produce the same bytes from the same fields, and read the same fields back from them.
Standard library only.
"""
import json
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "docs" / "protocol-test-vectors.json"

OPCODES = {"INFO": 0x01, "LIST": 0x02, "BEGIN": 0x03, "END": 0x04, "SET_ACTIVE": 0x05, "DELETE": 0x06, "ABORT": 0x07}
RESULTS = {
    "OK": 0x00, "UNKNOWN_COMMAND": 0x01, "BAD_REQUEST": 0x02, "BUSY": 0x03, "NO_SPACE": 0x04, "NOT_FOUND": 0x05,
    "CRC_MISMATCH": 0x06, "SIZE_MISMATCH": 0x07, "OUT_OF_ORDER": 0x08, "NOT_ALLOWED": 0x09, "NO_UPLOAD": 0x0A,
    "STORAGE_ERROR": 0x0B,
}
EVENTS = {"PROGRESS": 0xE1, "ACTIVE_CHANGED": 0xE2, "UPLOAD_FAILED": 0xE3}
THEME_TYPES = {"face": 0, "dice": 1, "picture": 2, "gif": 3}
FILE_TYPES = {"picture": 2, "gif": 3, "thumbnail": 4}
BASE_UUID = "a8cf{:04x}-90ff-4289-a952-96f6af47e3b5"


def u8(value):
    return struct.pack("<B", value)


def u16(value):
    return struct.pack("<H", value)


def u32(value):
    return struct.pack("<I", value)


def string(text):
    data = text.encode("ascii")
    assert len(data) <= 255
    return u8(len(data)) + data


def command(name, request_id, arguments=b""):
    return u8(OPCODES[name]) + u8(request_id) + arguments


def reply(name, request_id, result="OK", data=b""):
    return u8(OPCODES[name] | 0x80) + u8(request_id) + u8(RESULTS[result]) + data


def event(name, data):
    return u8(EVENTS[name]) + u8(0) + data


def piece(offset, data):
    return u32(offset) + data


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def message(name, sender, characteristic, fields, data):
    return {"name": name, "from": sender, "characteristic": characteristic, "fields": fields, "hex": data.hex()}


def main():
    messages = [
        message("info_request", "app", "control", {"opcode": "INFO", "request_id": 1}, command("INFO", 1)),
        message(
            "info_reply", "device", "status",
            {"opcode": "INFO", "request_id": 1, "result": "OK", "protocol_version": 1, "firmware": "0.2.0",
             "free_bytes": 3_100_000, "total_bytes": 4_063_232, "theme_count": 7, "active_id": "02_luffy"},
            reply("INFO", 1, "OK", u8(1) + string("0.2.0") + u32(3_100_000) + u32(4_063_232) + u8(7) + string("02_luffy")),
        ),
        message("list_request", "app", "control", {"opcode": "LIST", "request_id": 2, "first": 0},
                command("LIST", 2, u8(0))),
        message(
            "list_reply", "device", "status",
            {"opcode": "LIST", "request_id": 2, "result": "OK", "total": 7, "first": 0,
             "entries": [{"type": "face", "id": "face", "name": "Yuz"}, {"type": "dice", "id": "dice", "name": "d20"},
                         {"type": "picture", "id": "02_luffy", "name": "Luffy"}]},
            reply("LIST", 2, "OK", u8(7) + u8(0) + u8(3)
                  + u8(THEME_TYPES["face"]) + string("face") + string("Yuz")
                  + u8(THEME_TYPES["dice"]) + string("dice") + string("d20")
                  + u8(THEME_TYPES["picture"]) + string("02_luffy") + string("Luffy")),
        ),
        message("set_active_request", "app", "control", {"opcode": "SET_ACTIVE", "request_id": 9, "id": "02_luffy"},
                command("SET_ACTIVE", 9, string("02_luffy"))),
        message("set_active_reply_not_found", "device", "status",
                {"opcode": "SET_ACTIVE", "request_id": 9, "result": "NOT_FOUND"}, reply("SET_ACTIVE", 9, "NOT_FOUND")),
        message("delete_request_builtin", "app", "control", {"opcode": "DELETE", "request_id": 10, "id": "face"},
                command("DELETE", 10, string("face"))),
        message("delete_reply_not_allowed", "device", "status",
                {"opcode": "DELETE", "request_id": 10, "result": "NOT_ALLOWED"}, reply("DELETE", 10, "NOT_ALLOWED")),
        message("abort_request", "app", "control", {"opcode": "ABORT", "request_id": 11}, command("ABORT", 11)),
        message("active_changed_event", "device", "status", {"event": "ACTIVE_CHANGED", "id": "face"},
                event("ACTIVE_CHANGED", string("face"))),
    ]

    # A whole (tiny) upload: 522 bytes in pieces of at most 240
    file_data = bytes(range(256)) * 2 + b"PixelCharm"
    size, checksum, max_piece = len(file_data), crc32(file_data), 240
    upload = [
        message("begin_request", "app", "control",
                {"opcode": "BEGIN", "request_id": 3, "file_type": "picture", "size": size, "crc32": f"{checksum:08x}",
                 "id": "06_example", "name": "Example"},
                command("BEGIN", 3, u8(FILE_TYPES["picture"]) + u32(size) + u32(checksum) + string("06_example")
                        + string("Example"))),
        message("begin_reply", "device", "status",
                {"opcode": "BEGIN", "request_id": 3, "result": "OK", "max_piece": max_piece},
                reply("BEGIN", 3, "OK", u16(max_piece))),
    ]
    for offset in range(0, size, max_piece):
        chunk = file_data[offset:offset + max_piece]
        upload.append(message(f"piece_at_{offset}", "app", "data", {"offset": offset, "length": len(chunk)},
                              piece(offset, chunk)))
    upload += [
        message("progress_event", "device", "status", {"event": "PROGRESS", "bytes_received": size},
                event("PROGRESS", u32(size))),
        message("end_request", "app", "control", {"opcode": "END", "request_id": 4}, command("END", 4)),
        message("end_reply", "device", "status", {"opcode": "END", "request_id": 4, "result": "OK"}, reply("END", 4)),
        message("end_reply_crc_mismatch", "device", "status",
                {"opcode": "END", "request_id": 4, "result": "CRC_MISMATCH"}, reply("END", 4, "CRC_MISMATCH")),
        # A piece with the wrong offset: the device drops the upload at once and says why
        message("upload_failed_event", "device", "status", {"event": "UPLOAD_FAILED", "result": "OUT_OF_ORDER"},
                event("UPLOAD_FAILED", u8(RESULTS["OUT_OF_ORDER"]))),
    ]

    # Writes the device must refuse, and the result it must answer with
    refused = [
        {"name": "unknown_opcode", "hex": "4205", "expected_result": "UNKNOWN_COMMAND", "request_id": 5},
        {"name": "begin_too_short", "hex": command("BEGIN", 6, u8(2) + u32(100)).hex(), "expected_result": "BAD_REQUEST",
         "request_id": 6},
        {"name": "begin_uppercase_id", "hex": command("BEGIN", 7, u8(2) + u32(100) + u32(0) + string("Luffy")
                                                      + string("Luffy")).hex(),
         "expected_result": "BAD_REQUEST", "request_id": 7},
        {"name": "end_without_begin", "hex": command("END", 8).hex(), "expected_result": "NO_UPLOAD", "request_id": 8},
        {"name": "abort_without_begin", "hex": command("ABORT", 9).hex(), "expected_result": "NO_UPLOAD",
         "request_id": 9},
        {"name": "begin_built_in_id", "hex": command("BEGIN", 10, u8(2) + u32(100) + u32(0) + string("face")
                                                     + string("Face")).hex(),
         "expected_result": "NOT_ALLOWED", "request_id": 10},
        {"name": "delete_built_in", "hex": command("DELETE", 11, string("dice")).hex(), "expected_result": "NOT_ALLOWED",
         "request_id": 11},
    ]

    # Task 2.9: any command over a link that isn't paired with a passkey gets NOT_ALLOWED, with its own opcode
    # and request id. BLE refuses such writes first; this is the device's second lock. A write too short to have
    # a request id gets no answer at all.
    before_pairing = [
        {"name": "info_before_pairing", "hex": command("INFO", 12).hex(), "reply_hex": reply("INFO", 12, "NOT_ALLOWED").hex()},
        {"name": "set_active_before_pairing", "hex": command("SET_ACTIVE", 13, string("dice")).hex(),
         "reply_hex": reply("SET_ACTIVE", 13, "NOT_ALLOWED").hex()},
        {"name": "unknown_opcode_before_pairing", "hex": "4214", "reply_hex": "c21409"},
        {"name": "too_short_before_pairing", "hex": "01", "reply_hex": ""},
    ]

    vectors = {
        "protocol_version": 1,
        "about": "Made by tools/make_protocol_vectors.py from docs/protocol.md. Do not edit by hand.",
        "uuids": {"service": BASE_UUID.format(1), "control": BASE_UUID.format(2), "data": BASE_UUID.format(3),
                  "status": BASE_UUID.format(4)},
        "codes": {"opcodes": OPCODES, "results": RESULTS, "events": EVENTS, "theme_types": THEME_TYPES,
                  "file_types": FILE_TYPES},
        "crc32": [
            {"input_ascii": "123456789", "crc32": f"{crc32(b'123456789'):08x}"},
            {"input_ascii": "", "crc32": f"{crc32(b''):08x}"},
            {"input": "the upload_example file", "crc32": f"{checksum:08x}"},
        ],
        "messages": messages,
        "upload_example": {"file_hex": file_data.hex(), "size": size, "crc32": f"{checksum:08x}", "messages": upload},
        "refused": refused,
        "before_pairing": before_pairing,
    }
    OUT.write_text(json.dumps(vectors, indent=2) + "\n", encoding="utf-8")
    print(f"{OUT}: {len(messages)} messages, upload of {size} bytes in {len(upload) - 6} pieces, {len(refused)} refused")


if __name__ == "__main__":
    main()
