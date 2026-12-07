/// <reference types="jest" />
// (TypeScript 6 no longer loads @types packages by itself: the line above brings in Jest's describe/test/expect,
// for this file only, so the app's own code doesn't see them.)
//
// Tests for src/protocol against docs/protocol-test-vectors.json, the same examples the firmware's tests use
// (firmware/test/test_protocol). Same answer key, two students: C++ on the keychain, TypeScript on the phone.
//
// Each side is tested on its own job: the app must WRITE what it sends (commands, file pieces) byte for byte,
// and READ what the device sends (replies, events) back into the same fields.
import vectors from '../../../../docs/protocol-test-vectors.json';
import {
  commands,
  crc32,
  decodeStatus,
  Event,
  FileType,
  FileTypeName,
  filePiece,
  fromHex,
  isBuiltIn,
  isValidId,
  isValidName,
  nameOf,
  Opcode,
  PROTOCOL_VERSION,
  Reader,
  readBegin,
  readInfo,
  readList,
  Result,
  splitIntoPieces,
  StatusMessage,
  ThemeType,
  themeIdFrom,
  toAscii,
  toHex,
  Writer,
} from '..';

type Fields = Record<string, any>;
type Message = { name: string; from: 'app' | 'device'; characteristic: 'control' | 'data' | 'status'; fields: Fields; hex: string };

const messages = [...vectors.messages, ...vectors.upload_example.messages] as Message[];
const appMessages = messages.filter((m) => m.from === 'app');
const deviceMessages = messages.filter((m) => m.from === 'device');
const uploadFile = fromHex(vectors.upload_example.file_hex);
const ascii = (text: string) => Uint8Array.from(text, (c) => c.charCodeAt(0));

// ---------- Fields -> bytes, with the app's own encoders (what the app sends) ----------

function encode(m: Message): Uint8Array {
  const f = m.fields;
  if (m.characteristic === 'data') return filePiece(f.offset, uploadFile.subarray(f.offset, f.offset + f.length));
  switch (f.opcode) {
    case 'INFO':
      return commands.info(f.request_id);
    case 'LIST':
      return commands.list(f.request_id, f.first);
    case 'BEGIN':
      return commands.begin(f.request_id, {
        fileType: f.file_type as FileTypeName,
        size: f.size,
        crc32: parseInt(f.crc32, 16),
        id: f.id,
        name: f.name,
      });
    case 'END':
      return commands.end(f.request_id);
    case 'SET_ACTIVE':
      return commands.setActive(f.request_id, f.id);
    case 'DELETE':
      return commands.deleteTheme(f.request_id, f.id);
    case 'ABORT':
      return commands.abort(f.request_id);
  }
  throw new Error(`No encoder for ${m.name}`);
}

// ---------- Bytes -> fields, with the app's decoders (what the app receives) ----------

function fieldsOf(status: StatusMessage): Fields {
  if (status.kind === 'unknown') return { unknown: toHex(status.bytes) };
  if (status.kind === 'event') {
    if (status.event === 'PROGRESS') return { event: status.event, bytes_received: status.bytesReceived };
    if (status.event === 'ACTIVE_CHANGED') return { event: status.event, id: status.id };
    return { event: status.event, result: status.result };
  }
  const fields: Fields = { opcode: status.opcode, request_id: status.requestId, result: status.result };
  if (status.result !== 'OK') return fields;
  if (status.opcode === 'INFO') {
    const info = readInfo(status.data);
    return info
      ? {
          ...fields,
          protocol_version: info.protocolVersion,
          firmware: info.firmware,
          free_bytes: info.freeBytes,
          total_bytes: info.totalBytes,
          theme_count: info.themeCount,
          active_id: info.activeId,
        }
      : { ...fields, unreadable: true };
  }
  if (status.opcode === 'LIST') {
    const list = readList(status.data);
    return list ? { ...fields, total: list.total, first: list.first, entries: list.entries } : { ...fields, unreadable: true };
  }
  if (status.opcode === 'BEGIN') {
    const begin = readBegin(status.data);
    return begin ? { ...fields, max_piece: begin.maxPiece } : { ...fields, unreadable: true };
  }
  return fields;
}

// ---------- Tests ----------

describe('the codes', () => {
  test('are the ones in docs/protocol.md', () => {
    expect(PROTOCOL_VERSION).toBe(vectors.protocol_version);
    expect(Opcode).toEqual(vectors.codes.opcodes);
    expect(Result).toEqual(vectors.codes.results);
    expect(Event).toEqual(vectors.codes.events);
    expect(ThemeType).toEqual(vectors.codes.theme_types);
    expect(FileType).toEqual(vectors.codes.file_types);
  });
});

describe('crc32', () => {
  test.each(vectors.crc32 as { input_ascii?: string; crc32: string }[])('matches the example %#', (example) => {
    const input = example.input_ascii !== undefined ? ascii(example.input_ascii) : uploadFile;
    expect(crc32(input).toString(16).padStart(8, '0')).toBe(example.crc32);
  });

  // The device computes it as the pieces arrive: piece by piece must give the same as all at once
  test.each([1, 7, 240, 521])('piece by piece (%i bytes) equals all at once', (size) => {
    let crc = 0;
    for (const piece of splitIntoPieces(uploadFile, size)) crc = crc32(piece.bytes, crc);
    expect(crc).toBe(crc32(uploadFile));
  });
});

describe('what the app sends', () => {
  test.each(appMessages.map((m) => [m.name, m] as const))('%s: fields -> the example bytes', (_, m) => {
    expect(toHex(encode(m))).toBe(m.hex);
  });

  test('a file is cut into exactly the example pieces', () => {
    const pieces = [...splitIntoPieces(uploadFile, 240)].map((p) => toHex(filePiece(p.offset, p.bytes)));
    expect(pieces).toEqual(appMessages.filter((m) => m.characteristic === 'data').map((m) => m.hex));
  });
});

describe('what the device sends', () => {
  test.each(deviceMessages.map((m) => [m.name, m] as const))('%s: bytes -> the example fields', (_, m) => {
    expect(fieldsOf(decodeStatus(fromHex(m.hex)))).toEqual(m.fields);
  });

  test('a byte outside the reply and event ranges is not mistaken for either', () => {
    expect(decodeStatus(fromHex('420500')).kind).toBe('unknown');
  });

  test('an event with bytes left over is not trusted', () => {
    expect(decodeStatus(fromHex('e1000a02000000')).kind).toBe('unknown');
  });

  test('a reply too short to read is not trusted', () => {
    const reply = decodeStatus(fromHex('810100' + '01'));
    expect(reply.kind).toBe('reply');
    if (reply.kind === 'reply') expect(readInfo(reply.data)).toBeNull();
  });
});

describe('before pairing (task 2.9)', () => {
  // Every command over a link that isn't paired gets NOT_ALLOWED, with the command's own opcode and request id,
  // so the app can match the reply to what it sent and say "pair first"
  const answered = (vectors.before_pairing as { name: string; hex: string; reply_hex: string }[]).filter(
    (example) => example.reply_hex !== '',
  );

  test.each(answered.map((x) => [x.name, x] as const))('%s: the reply reads as NOT_ALLOWED', (_, x) => {
    const command = fromHex(x.hex);
    const reply = decodeStatus(fromHex(x.reply_hex));
    expect(reply.kind).toBe('reply');
    if (reply.kind !== 'reply') return;
    expect(reply.opcode).toBe(nameOf(Opcode, command[0])); // the reply names the command it answers
    expect(reply.requestId).toBe(command[1]);
    expect(reply.result).toBe('NOT_ALLOWED');
  });
});

describe('the app catches the writes the device would refuse', () => {
  // The refused examples that are about ids: the app's own checks stop them before they are sent
  const ids = (vectors.refused as { name: string; hex: string }[])
    .map((example) => ({ name: example.name, bytes: fromHex(example.hex) }))
    .filter(({ bytes }) => bytes[0] === Opcode.BEGIN || bytes[0] === Opcode.DELETE)
    .map(({ name, bytes }) => {
      const r = new Reader(bytes.subarray(2));
      if (bytes[0] === Opcode.BEGIN) {
        r.u8();
        r.u32();
        r.u32();
      }
      return { name, id: r.string(), readable: r.ok };
    });

  test.each(ids.map((x) => [x.name, x] as const))('%s', (_, x) => {
    const appWouldSend = x.readable && isValidId(x.id) && !isBuiltIn(x.id);
    expect(appWouldSend).toBe(false);
  });
});

describe('Reader and Writer', () => {
  test('little-endian: the small end first', () => {
    expect(toHex(new Writer().u16(0x0201).u32(522).toBytes())).toBe('01020a020000');
    const r = new Reader(fromHex('0a020000'));
    expect(r.u32()).toBe(522);
  });

  test('a u32 above 2^31 stays positive', () => {
    expect(new Reader(fromHex('ffffffff')).u32()).toBe(0xffffffff);
  });

  test('reading past the end fails, and stays failed', () => {
    const r = new Reader(fromHex('010203'));
    expect(r.u16()).toBe(0x0201);
    expect(r.ok).toBe(true);
    expect(r.u32()).toBe(0);
    expect(r.ok).toBe(false);
    expect(r.u8()).toBe(0); // would fit, but the reader already failed
    expect(r.ok).toBe(false);
  });

  test('a string longer than the message fails', () => {
    const r = new Reader(fromHex('056162'));
    expect(r.string()).toBe('');
    expect(r.ok).toBe(false);
  });

  test('strings are cut at 255, like the firmware', () => {
    const bytes = new Writer().string('x'.repeat(300)).toBytes();
    expect(bytes[0]).toBe(255);
    expect(bytes.length).toBe(256);
  });

  test('non-ASCII text is refused instead of sent garbled', () => {
    expect(() => new Writer().string('Gün')).toThrow(/ASCII/);
  });
});

describe('theme ids and names', () => {
  test.each(['face', '02_luffy', 'a', 'abcdefghijklmnopqrstuvwx'])('"%s" is a valid id', (id) => {
    expect(isValidId(id)).toBe(true);
  });

  test.each(['', 'Luffy', '02-luffy', 'kedi.jpg', 'a b', 'abcdefghijklmnopqrstuvwxy', 'çay'])('"%s" is not', (id) => {
    expect(isValidId(id)).toBe(false);
  });

  test('names: printable ASCII, at most 24', () => {
    expect(isValidName('Gun Batimi')).toBe(true);
    expect(isValidName('')).toBe(true);
    expect(isValidName('Gün Batımı')).toBe(false);
    expect(isValidName('x'.repeat(25))).toBe(false);
  });

  test('Turkish letters become ASCII', () => {
    expect(toAscii('Gün Batımı')).toBe('Gun Batimi');
    expect(toAscii('ÇĞİÖŞÜ çğıöşü')).toBe('CGIOSU cgiosu');
  });

  test('ids are made from names', () => {
    expect(themeIdFrom('Kedi Fotoğrafı')).toBe('kedi_fotografi');
    expect(themeIdFrom('  Luffy -- PFP!! ')).toBe('luffy_pfp');
    expect(themeIdFrom('!!!')).toBe('resim');
    const long = themeIdFrom('Bu çok uzun bir tema adı, gerçekten çok uzun');
    expect(isValidId(long)).toBe(true);
    expect(long.endsWith('_')).toBe(false);
  });
});
