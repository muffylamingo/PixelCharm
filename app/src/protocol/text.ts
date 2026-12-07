// Theme ids and names, by the rules of docs/protocol.md: ids are 1-24 characters of a-z, 0-9 and _ ; names are up
// to 24 printable ASCII characters (the keychain's fonts have no ç, ğ, ı, ö, ş, ü).
import { MAX_ID_LENGTH, MAX_NAME_LENGTH } from './codes';

export function isValidId(id: string): boolean {
  return id.length >= 1 && id.length <= MAX_ID_LENGTH && /^[a-z0-9_]+$/.test(id);
}

export function isBuiltIn(id: string): boolean {
  return id === 'face' || id === 'dice';
}

export function isValidName(name: string): boolean {
  return name.length <= MAX_NAME_LENGTH && /^[\x20-\x7e]*$/.test(name);
}

/** "Gün Batımı" -> "Gun Batimi". Turkish ı and İ first: they don't break down into a letter + a mark like ç or ü. */
export function toAscii(text: string): string {
  return text
    .replace(/ı/g, 'i')
    .replace(/İ/g, 'I')
    .normalize('NFKD')
    .replace(/[^\x20-\x7e]/g, '');
}

/** A theme id made from a name: "Kedi Fotoğrafı" -> "kedi_fotografi" */
export function themeIdFrom(text: string): string {
  const id = toAscii(text)
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '_')
    .replace(/^_+|_+$/g, '')
    .slice(0, MAX_ID_LENGTH)
    .replace(/_+$/, '');
  return id || 'resim';
}

/** A name the keychain can show: ASCII, at most 24 characters */
export function themeNameFrom(text: string): string {
  return toAscii(text).trim().slice(0, MAX_NAME_LENGTH);
}
