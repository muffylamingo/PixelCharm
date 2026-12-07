// Talks the protocol of docs/protocol.md with a connected keychain: writes commands to Control, matches the replies
// that come back on Status by their request id (the number on the order slip), passes events on, and uploads files
// over Data. src/protocol/ knows what the bytes mean; this file only moves them.
import type { Device, Subscription } from 'react-native-ble-plx';

import {
  BeginArgs,
  commands,
  crc32,
  decodeStatus,
  DeviceEvent,
  filePiece,
  FLOW_WINDOW,
  InfoReply,
  readBegin,
  readInfo,
  readList,
  Reply,
  ResultName,
  splitIntoPieces,
  ThemeEntry,
} from '@/protocol';

import { base64ToBytes, bytesToBase64 } from './base64';
import { PIXELCHARM } from './uuids';

const TIMEOUT_MS = 5000;
const PIECE_OVERHEAD = 3 + 4; // a write carries MTU - 3 bytes, and every piece starts with its 4-byte offset

/** A command the keychain answered with something other than OK, or an upload it stopped (UPLOAD_FAILED) */
export class ProtocolError extends Error {
  constructor(
    readonly command: string,
    readonly result: ResultName | `0x${string}`,
  ) {
    super(`${command}: ${result}`);
  }
}

type Pending = { resolve: (reply: Reply) => void; reject: (error: Error) => void; timer: ReturnType<typeof setTimeout> };

export class PixelCharmClient {
  private nextRequestId = 1;
  private readonly pending = new Map<number, Pending>();
  private readonly listeners = new Set<(event: DeviceEvent) => void>();
  private readonly status: Subscription;

  constructor(private readonly device: Device) {
    // Subscribe to Status first: every reply and event arrives there as a notification
    this.status = device.monitorCharacteristicForService(PIXELCHARM.service, PIXELCHARM.status, (error, characteristic) => {
      if (error || !characteristic?.value) return; // the connection dropped: DeviceContext handles that
      const message = decodeStatus(base64ToBytes(characteristic.value));
      if (message.kind === 'reply') {
        const waiting = this.pending.get(message.requestId);
        if (!waiting) return; // a late reply to a command that already timed out
        clearTimeout(waiting.timer);
        this.pending.delete(message.requestId);
        waiting.resolve(message);
      } else if (message.kind === 'event') {
        this.listeners.forEach((listener) => listener(message));
      }
    });
  }

  /** Sends one command and waits for the reply with the same request id */
  async send(build: (requestId: number) => Uint8Array, timeoutMs = TIMEOUT_MS): Promise<Reply> {
    const requestId = this.nextRequestId;
    this.nextRequestId = (this.nextRequestId % 255) + 1; // 1..255, then around again
    const reply = new Promise<Reply>((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(requestId);
        reject(new Error('Cihaz cevap vermedi.'));
      }, timeoutMs);
      this.pending.set(requestId, { resolve, reject, timer });
    });
    await this.device.writeCharacteristicWithResponseForService(
      PIXELCHARM.service,
      PIXELCHARM.control,
      bytesToBase64(build(requestId)),
    );
    return reply;
  }

  /** send() that throws a ProtocolError unless the result is OK */
  private async sendOk(name: string, build: (requestId: number) => Uint8Array, timeoutMs?: number): Promise<Reply> {
    const reply = await this.send(build, timeoutMs);
    if (reply.result !== 'OK') throw new ProtocolError(name, reply.result);
    return reply;
  }

  async info(timeoutMs?: number): Promise<InfoReply> {
    const info = readInfo((await this.sendOk('INFO', commands.info, timeoutMs)).data);
    if (!info) throw new Error('INFO cevabı okunamadı.');
    return info;
  }

  /** Every theme on the keychain. LIST answers as many as fit in one notification, so ask until all have come. */
  async list(): Promise<ThemeEntry[]> {
    const themes: ThemeEntry[] = [];
    let total = 1;
    while (themes.length < total) {
      const list = readList((await this.sendOk('LIST', (id) => commands.list(id, themes.length))).data);
      if (!list || list.entries.length === 0) break;
      total = list.total;
      themes.push(...list.entries);
    }
    return themes;
  }

  async setActive(id: string): Promise<void> {
    await this.sendOk('SET_ACTIVE', (requestId) => commands.setActive(requestId, id));
  }

  async deleteTheme(id: string): Promise<void> {
    await this.sendOk('DELETE', (requestId) => commands.deleteTheme(requestId, id));
  }

  /**
   * Uploads one file (docs/protocol.md, "Uploading a theme"): BEGIN, the pieces on Data, the last PROGRESS, END.
   * Flow control: never more than FLOW_WINDOW bytes ahead of the last PROGRESS, so the keychain's flash keeps up.
   * onProgress gets the bytes the keychain has stored so far.
   */
  async upload(file: Uint8Array, args: Omit<BeginArgs, 'size' | 'crc32'>, onProgress?: (stored: number) => void) {
    const begin = readBegin(
      (await this.sendOk('BEGIN', (id) => commands.begin(id, { ...args, size: file.length, crc32: crc32(file) }))).data,
    );
    if (!begin) throw new Error('BEGIN cevabı okunamadı.');
    const pieceSize = Math.min(begin.maxPiece, this.device.mtu - PIECE_OVERHEAD);

    // PROGRESS and UPLOAD_FAILED arrive as events; wake up whoever is waiting for them
    let stored = 0;
    let failed: ResultName | `0x${string}` | null = null;
    let wake: (() => void) | null = null;
    const stopListening = this.onEvent((event) => {
      if (event.event === 'PROGRESS') {
        stored = event.bytesReceived;
        onProgress?.(stored);
      } else if (event.event === 'UPLOAD_FAILED') {
        failed = event.result;
      } else {
        return;
      }
      wake?.();
    });
    const waitUntil = async (needed: number) => {
      while (stored < needed && !failed) {
        let timer: ReturnType<typeof setTimeout> | undefined;
        const progressed = new Promise<'progress'>((resolve) => (wake = () => resolve('progress')));
        const timedOut = new Promise<'timeout'>((resolve) => (timer = setTimeout(() => resolve('timeout'), TIMEOUT_MS)));
        const outcome = await Promise.race([progressed, timedOut]);
        clearTimeout(timer);
        if (outcome === 'timeout') throw new Error('Cihaz yüklemeyi takip etmiyor.');
      }
      if (failed) throw new ProtocolError('UPLOAD', failed);
    };

    try {
      for (const piece of splitIntoPieces(file, pieceSize)) {
        await waitUntil(piece.offset + piece.bytes.length - FLOW_WINDOW); // stay inside the window
        await this.device.writeCharacteristicWithoutResponseForService(
          PIXELCHARM.service,
          PIXELCHARM.data,
          bytesToBase64(filePiece(piece.offset, piece.bytes)),
        );
      }
      await waitUntil(file.length); // the last PROGRESS: every byte is on the flash
      await this.sendOk('END', commands.end, 15_000); // renaming and updating index.json can take a moment
    } finally {
      stopListening();
    }
  }

  /** Events the device sends by itself (ACTIVE_CHANGED, PROGRESS...). Returns a function that stops listening. */
  onEvent(listener: (event: DeviceEvent) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  /** Stops listening and fails whatever is still waiting. Call it when the connection goes away. */
  close(): void {
    this.status.remove();
    this.pending.forEach((waiting) => {
      clearTimeout(waiting.timer);
      waiting.reject(new Error('Bağlantı kapandı.'));
    });
    this.pending.clear();
    this.listeners.clear();
  }
}

/** What to do when the keychain won't talk to this phone (task 2.9: only paired phones may send commands) */
export const PAIRING_HINT =
  "Anahtarlık bu telefonla eşleşmemiş. Anahtarlıkta A ve B'ye birlikte 3 sn bas, ekranda kod çıkınca tekrar bağlan ve " +
  "kodu gir. Anahtarlıkta eşleşmeler silindiyse önce telefonun Bluetooth ayarlarından PixelCharm'ı unut.";

/**
 * A short Turkish sentence for a result code (docs/protocol.md, "Results" and "What happens when something goes wrong").
 * command tells NOT_ALLOWED apart: for BEGIN and DELETE it is the face or the die, otherwise a phone that isn't paired.
 */
export function describeResult(result: string, command?: string): string {
  switch (result) {
    case 'NO_SPACE':
      return 'Anahtarlıkta yer yok. Cihazdakiler sekmesinden bir tema silip tekrar dene.';
    case 'BUSY':
      return 'Anahtarlık başka bir yüklemeyle meşgul. Biraz sonra tekrar dene.';
    case 'CRC_MISMATCH':
    case 'SIZE_MISMATCH':
    case 'OUT_OF_ORDER':
      return 'Dosya bozuk ulaştı. Tekrar dene.';
    case 'NOT_FOUND':
      return 'Bu tema anahtarlıkta yok.';
    case 'NOT_ALLOWED':
      return command === 'DELETE' || command === 'BEGIN' ? 'Yüz ve zar silinemez, değiştirilemez.' : PAIRING_HINT;
    case 'STORAGE_ERROR':
      return 'Anahtarlığın hafızasına yazılamadı.';
    case 'BAD_REQUEST':
      return 'Anahtarlık isteği anlamadı (geçersiz ad ya da dosya).';
    default:
      return `Anahtarlık hata verdi: ${result}`;
  }
}
