// react-native-ble-plx hands characteristic values over as base64 text ("ZA==" is the single byte 0x64 = 100).
// These turn that text back into bytes. Plain TypeScript, no React Native in it, so it can be unit tested (2.7).

const ALPHABET = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';

/** "ZA==" -> Uint8Array [0x64]. Every 4 characters carry 3 bytes; "=" pads the end. */
export function base64ToBytes(text: string): Uint8Array {
  const clean = text.replace(/[^A-Za-z0-9+/]/g, '');
  const bytes = new Uint8Array(Math.floor((clean.length * 3) / 4));
  let bits = 0;
  let bitCount = 0;
  let index = 0;
  for (const char of clean) {
    bits = (bits << 6) | ALPHABET.indexOf(char);
    bitCount += 6;
    if (bitCount >= 8) {
      bitCount -= 8;
      bytes[index++] = (bits >> bitCount) & 0xff;
    }
  }
  return bytes.subarray(0, index);
}

/** Bytes -> base64, for writing to a characteristic (used from 2.7 on). */
export function bytesToBase64(bytes: Uint8Array): string {
  let text = '';
  for (let i = 0; i < bytes.length; i += 3) {
    const chunk = (bytes[i] << 16) | ((bytes[i + 1] ?? 0) << 8) | (bytes[i + 2] ?? 0);
    const characters = Math.min(4, Math.ceil(((bytes.length - i) * 4) / 3));
    for (let j = 0; j < 4; j++) {
      text += j < characters ? ALPHABET[(chunk >> (18 - 6 * j)) & 0x3f] : '=';
    }
  }
  return text;
}

/** A base64 value that holds plain ASCII text, like the firmware version "0.2.0-dev". */
export function base64ToText(text: string): string {
  return String.fromCharCode(...base64ToBytes(text));
}
