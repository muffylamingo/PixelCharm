// Building and reading the protocol's bytes, the same way as Writer and Reader in firmware/src/ble/protocol.h.
// Numbers are little-endian (the small end first); a string is a length byte and then that many ASCII characters.

/** Builds a message one field at a time: new Writer().u8(1).string('face').toBytes() */
export class Writer {
  private readonly bytes: number[] = [];

  u8(value: number): this {
    this.bytes.push(value & 0xff);
    return this;
  }

  u16(value: number): this {
    return this.little(value, 2);
  }

  u32(value: number): this {
    return this.little(value, 4);
  }

  /** ASCII only: the keychain's fonts have no other letters (use toAscii() first). Cut at 255, like the firmware. */
  string(text: string): this {
    const length = Math.min(text.length, 255);
    this.u8(length);
    for (let i = 0; i < length; i++) {
      const code = text.charCodeAt(i);
      if (code > 0x7f) throw new Error(`Not ASCII: "${text}" (use toAscii first)`);
      this.bytes.push(code);
    }
    return this;
  }

  raw(data: Uint8Array): this {
    for (const byte of data) this.bytes.push(byte);
    return this;
  }

  get size(): number {
    return this.bytes.length;
  }

  toBytes(): Uint8Array {
    return Uint8Array.from(this.bytes);
  }

  private little(value: number, count: number): this {
    for (let i = 0; i < count; i++) this.bytes.push(Math.floor(value / 2 ** (8 * i)) & 0xff);
    return this;
  }
}

/**
 * Reads a received message front to back. Reading past the end fails, and once one read failed every later one
 * fails too, so a parser can do all its reads and check ok once at the end (as in the firmware).
 */
export class Reader {
  private position = 0;
  private failed = false;

  constructor(private readonly data: Uint8Array) {}

  u8(): number {
    return this.little(1);
  }

  u16(): number {
    return this.little(2);
  }

  u32(): number {
    return this.little(4);
  }

  string(): string {
    const length = this.u8();
    if (this.failed || this.data.length - this.position < length) {
      this.failed = true;
      return '';
    }
    const text = String.fromCharCode(...this.data.subarray(this.position, this.position + length));
    this.position += length;
    return text;
  }

  get ok(): boolean {
    return !this.failed;
  }

  get atEnd(): boolean {
    return this.position === this.data.length;
  }

  private little(count: number): number {
    if (this.failed || this.data.length - this.position < count) {
      this.failed = true;
      return 0;
    }
    let value = 0;
    for (let i = 0; i < count; i++) value += this.data[this.position + i] * 2 ** (8 * i);
    this.position += count;
    return value;
  }
}

export function toHex(data: Uint8Array): string {
  return Array.from(data, (byte) => byte.toString(16).padStart(2, '0')).join('');
}

export function fromHex(hex: string): Uint8Array {
  const bytes = new Uint8Array(hex.length / 2);
  for (let i = 0; i < bytes.length; i++) bytes[i] = parseInt(hex.substr(i * 2, 2), 16);
  return bytes;
}
