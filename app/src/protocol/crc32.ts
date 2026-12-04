// CRC32 as in zip, PNG and Python's zlib.crc32: the 4-byte fingerprint the device checks after an upload.
// The same function as crc32() in firmware/src/ble/protocol.h, with a lookup table to be quick on a 1 MB GIF.
// Can be fed piece by piece: crc32(b, crc32(a)) === crc32(a + b).

const TABLE = (() => {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let bit = 0; bit < 8; bit++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c >>> 0;
  }
  return table;
})();

export function crc32(data: Uint8Array, previous = 0): number {
  let crc = ~previous >>> 0;
  for (const byte of data) crc = TABLE[(crc ^ byte) & 0xff] ^ (crc >>> 8);
  return ~crc >>> 0;
}
