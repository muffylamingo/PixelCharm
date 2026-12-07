// The numbers of the BLE protocol (docs/protocol.md). The firmware has the same ones in firmware/src/ble/protocol.h;
// the tests check both against docs/protocol-test-vectors.json, so they can't drift apart.

export const PROTOCOL_VERSION = 1;
export const REPLY_BIT = 0x80; // a reply's opcode is the command's opcode with this bit set
export const MAX_ID_LENGTH = 24;
export const MAX_NAME_LENGTH = 24;
export const PROGRESS_STEP = 4096; // the device sends PROGRESS every this many bytes of an upload
export const FLOW_WINDOW = 8 * 1024; // the app never runs more than this far ahead of the last PROGRESS

/** Commands, written to the Control characteristic */
export const Opcode = {
  INFO: 0x01,
  LIST: 0x02,
  BEGIN: 0x03,
  END: 0x04,
  SET_ACTIVE: 0x05,
  DELETE: 0x06,
  ABORT: 0x07,
} as const;

/** The result byte of every reply */
export const Result = {
  OK: 0x00,
  UNKNOWN_COMMAND: 0x01,
  BAD_REQUEST: 0x02,
  BUSY: 0x03,
  NO_SPACE: 0x04,
  NOT_FOUND: 0x05,
  CRC_MISMATCH: 0x06,
  SIZE_MISMATCH: 0x07,
  OUT_OF_ORDER: 0x08,
  NOT_ALLOWED: 0x09,
  NO_UPLOAD: 0x0a,
  STORAGE_ERROR: 0x0b,
} as const;

/** What the device sends without being asked */
export const Event = {
  PROGRESS: 0xe1,
  ACTIVE_CHANGED: 0xe2,
  UPLOAD_FAILED: 0xe3,
} as const;

/** Theme types in LIST */
export const ThemeType = {
  face: 0,
  dice: 1,
  picture: 2,
  gif: 3,
} as const;

/** File types in BEGIN */
export const FileType = {
  picture: 2,
  gif: 3,
  thumbnail: 4,
} as const;

export type OpcodeName = keyof typeof Opcode;
export type ResultName = keyof typeof Result;
export type EventName = keyof typeof Event;
export type ThemeTypeName = keyof typeof ThemeType;
export type FileTypeName = keyof typeof FileType;

/** The name of a code, or "0x42" for one the table doesn't know (a newer firmware, a corrupted message) */
export function nameOf<T extends Record<string, number>>(codes: T, value: number): (keyof T & string) | `0x${string}` {
  for (const [name, code] of Object.entries(codes)) {
    if (code === value) return name as keyof T & string;
  }
  return `0x${value.toString(16).padStart(2, '0')}`;
}
