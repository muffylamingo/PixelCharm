// Talks the protocol of docs/protocol.md with a connected keychain: writes commands to Control, matches the replies
// that come back on Status by their request id (the number on the order slip), and passes events on.
// src/protocol/ knows what the bytes mean; this file only moves them.
import type { Device, Subscription } from 'react-native-ble-plx';

import { commands, decodeStatus, DeviceEvent, InfoReply, readInfo, Reply } from '@/protocol';

import { base64ToBytes, bytesToBase64 } from './base64';
import { PIXELCHARM } from './uuids';

const TIMEOUT_MS = 5000;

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
  async send(build: (requestId: number) => Uint8Array): Promise<Reply> {
    const requestId = this.nextRequestId;
    this.nextRequestId = (this.nextRequestId % 255) + 1; // 1..255, then around again
    const reply = new Promise<Reply>((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(requestId);
        reject(new Error('Cihaz cevap vermedi.'));
      }, TIMEOUT_MS);
      this.pending.set(requestId, { resolve, reject, timer });
    });
    await this.device.writeCharacteristicWithResponseForService(
      PIXELCHARM.service,
      PIXELCHARM.control,
      bytesToBase64(build(requestId)),
    );
    return reply;
  }

  async info(): Promise<InfoReply> {
    const reply = await this.send(commands.info);
    const info = reply.result === 'OK' ? readInfo(reply.data) : null;
    if (!info) throw new Error(`INFO: ${reply.result}`);
    return info;
  }

  /** Events the device sends by itself (ACTIVE_CHANGED, PROGRESS...). Returns a function that stops listening. */
  onEvent(listener: (event: DeviceEvent) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  /** Stops listening and fails whatever is still waiting. Call it when the screen goes away. */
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
