// The messages of docs/protocol.md: what the app sends (commands, file pieces) and what the device sends back
// (replies, events). Plain TypeScript with no Bluetooth in it: src/ble/ moves these bytes, this file gives them meaning.
import { Reader, Writer } from './bytes';
import {
  Event,
  EventName,
  FileType,
  FileTypeName,
  nameOf,
  Opcode,
  OpcodeName,
  REPLY_BIT,
  Result,
  ResultName,
  ThemeType,
  ThemeTypeName,
} from './codes';

// ---------- Commands (app -> Control) ----------
// Every command is: opcode, request id (chosen by the app, copied into the reply), arguments.

export type BeginArgs = {
  fileType: FileTypeName;
  size: number;
  crc32: number;
  id: string;
  name: string; // empty: the device uses the id
};

function start(opcode: number, requestId: number): Writer {
  return new Writer().u8(opcode).u8(requestId);
}

export const commands = {
  info: (requestId: number) => start(Opcode.INFO, requestId).toBytes(),
  list: (requestId: number, first: number) => start(Opcode.LIST, requestId).u8(first).toBytes(),
  begin: (requestId: number, args: BeginArgs) =>
    start(Opcode.BEGIN, requestId)
      .u8(FileType[args.fileType])
      .u32(args.size)
      .u32(args.crc32)
      .string(args.id)
      .string(args.name)
      .toBytes(),
  end: (requestId: number) => start(Opcode.END, requestId).toBytes(),
  setActive: (requestId: number, id: string) => start(Opcode.SET_ACTIVE, requestId).string(id).toBytes(),
  deleteTheme: (requestId: number, id: string) => start(Opcode.DELETE, requestId).string(id).toBytes(),
  abort: (requestId: number) => start(Opcode.ABORT, requestId).toBytes(),
};

// ---------- File pieces (app -> Data) ----------

/** One piece: u32 offset (where in the file it goes) + the bytes */
export function filePiece(offset: number, bytes: Uint8Array): Uint8Array {
  return new Writer().u32(offset).raw(bytes).toBytes();
}

/** Cuts a file into pieces of at most maxPiece bytes, in order (the device refuses any other order) */
export function* splitIntoPieces(file: Uint8Array, maxPiece: number): Generator<{ offset: number; bytes: Uint8Array }> {
  for (let offset = 0; offset < file.length; offset += maxPiece) {
    yield { offset, bytes: file.subarray(offset, offset + maxPiece) };
  }
}

// ---------- What the device sends (Status) ----------

export type Reply = {
  kind: 'reply';
  opcode: OpcodeName | `0x${string}`;
  requestId: number;
  result: ResultName | `0x${string}`;
  /** The reply's data, ready to read with readInfo / readList / readBegin (only when result is OK) */
  data: Reader;
};

export type DeviceEvent =
  | { kind: 'event'; event: 'PROGRESS'; bytesReceived: number }
  | { kind: 'event'; event: 'ACTIVE_CHANGED'; id: string }
  | { kind: 'event'; event: 'UPLOAD_FAILED'; result: ResultName | `0x${string}` };

export type StatusMessage = Reply | DeviceEvent | { kind: 'unknown'; bytes: Uint8Array };

/** Everything on Status starts with what it is: 0x81-0xDF a reply, 0xE0-0xEF an event. Check the range, not the bit. */
export function decodeStatus(bytes: Uint8Array): StatusMessage {
  const r = new Reader(bytes);
  const first = r.u8();
  if (first > REPLY_BIT && first < 0xe0) {
    const requestId = r.u8();
    const result = nameOf(Result, r.u8());
    if (!r.ok) return { kind: 'unknown', bytes };
    return { kind: 'reply', opcode: nameOf(Opcode, first & ~REPLY_BIT), requestId, result, data: r };
  }
  if (first >= 0xe0 && first <= 0xef) {
    r.u8(); // always 0
    const event = nameOf(Event, first) as EventName | `0x${string}`;
    let message: DeviceEvent | null = null;
    if (event === 'PROGRESS') message = { kind: 'event', event, bytesReceived: r.u32() };
    if (event === 'ACTIVE_CHANGED') message = { kind: 'event', event, id: r.string() };
    if (event === 'UPLOAD_FAILED') message = { kind: 'event', event, result: nameOf(Result, r.u8()) };
    if (message && r.ok && r.atEnd) return message;
  }
  return { kind: 'unknown', bytes };
}

// ---------- The data of OK replies ----------

export type InfoReply = {
  protocolVersion: number;
  firmware: string;
  freeBytes: number;
  totalBytes: number;
  themeCount: number;
  activeId: string;
};

export type ThemeEntry = { type: ThemeTypeName | `0x${string}`; id: string; name: string };

export type ListReply = { total: number; first: number; entries: ThemeEntry[] };

/** Each returns null if the data is too short or too long: a message the app doesn't understand */
export function readInfo(data: Reader): InfoReply | null {
  const info = {
    protocolVersion: data.u8(),
    firmware: data.string(),
    freeBytes: data.u32(),
    totalBytes: data.u32(),
    themeCount: data.u8(),
    activeId: data.string(),
  };
  return data.ok && data.atEnd ? info : null;
}

export function readList(data: Reader): ListReply | null {
  const total = data.u8();
  const first = data.u8();
  const count = data.u8();
  const entries: ThemeEntry[] = [];
  for (let i = 0; i < count && data.ok; i++) {
    entries.push({ type: nameOf(ThemeType, data.u8()), id: data.string(), name: data.string() });
  }
  return data.ok && data.atEnd ? { total, first, entries } : null;
}

export function readBegin(data: Reader): { maxPiece: number } | null {
  const maxPiece = data.u16();
  return data.ok && data.atEnd ? { maxPiece } : null;
}
