// Talking to a PixelCharm keychain: finding it, connecting, reading what it is and how full its battery is.
// Everything Bluetooth goes through this file, so the screens never touch react-native-ble-plx directly.
import { BleError, BleErrorCode, BleManager, Device, ScanMode, State, Subscription } from 'react-native-ble-plx';

import { base64ToBytes, base64ToText } from './base64';
import { BATTERY, DEVICE_INFORMATION, PIXELCHARM, PREFERRED_MTU } from './uuids';

/** One BleManager for the whole app: it owns the phone's Bluetooth connection to the native module. */
export const bleManager = new BleManager();

export type FoundDevice = {
  id: string; // Android: the MAC address. iPhone: a random id the phone gives the device
  name: string;
  rssi: number | null; // signal strength in dBm: -40 is very close, -90 far away
};

export type DeviceInfo = {
  manufacturer: string;
  model: string;
  firmware: string;
};

/** Calls back with the Bluetooth state now and on every change: 'PoweredOn', 'PoweredOff', 'Unauthorized'... */
export function watchBluetoothState(listener: (state: State) => void): Subscription {
  return bleManager.onStateChange(listener, true);
}

/**
 * Looks for keychains: only devices that advertise the PixelCharm service UUID show up (docs/protocol.md,
 * "Services"), not printers or headphones. Returns a function that stops the scan.
 */
export function scanForPixelCharms(onFound: (device: FoundDevice) => void, onError: (message: string) => void): () => void {
  bleManager
    .startDeviceScan([PIXELCHARM.service], { scanMode: ScanMode.LowLatency, allowDuplicates: false }, (error, device) => {
      if (error) {
        onError(describeError(error));
        return;
      }
      if (device) {
        // The firmware puts its name in the scan response; some phones only show the GAP name
        onFound({ id: device.id, name: device.localName ?? device.name ?? 'PixelCharm', rssi: device.rssi });
      }
    })
    .catch((error: BleError) => onError(describeError(error)));
  return () => {
    bleManager.stopDeviceScan().catch(() => {});
  };
}

/** Connects, asks for the big MTU and learns the device's services (the "mini map"). */
export async function connect(id: string): Promise<Device> {
  const device = await bleManager.connectToDevice(id, { requestMTU: PREFERRED_MTU, timeout: 10_000 });
  return device.discoverAllServicesAndCharacteristics();
}

export async function disconnect(id: string): Promise<void> {
  await bleManager.cancelDeviceConnection(id).catch(() => {});
}

/** Called once when the device goes away (out of range, switched off, or we disconnected). */
export function onDisconnected(id: string, listener: () => void): Subscription {
  return bleManager.onDeviceDisconnected(id, () => listener());
}

export async function readDeviceInfo(device: Device): Promise<DeviceInfo> {
  const read = async (characteristic: string) => {
    const result = await device.readCharacteristicForService(DEVICE_INFORMATION.service, characteristic);
    return result.value ? base64ToText(result.value) : '?';
  };
  return {
    manufacturer: await read(DEVICE_INFORMATION.manufacturer),
    model: await read(DEVICE_INFORMATION.model),
    firmware: await read(DEVICE_INFORMATION.firmware),
  };
}

/** The battery level is one byte, 0-100. */
function batteryPercent(value: string | null): number | null {
  if (!value) return null;
  const bytes = base64ToBytes(value);
  return bytes.length > 0 ? bytes[0] : null;
}

export async function readBattery(device: Device): Promise<number | null> {
  const result = await device.readCharacteristicForService(BATTERY.service, BATTERY.level);
  return batteryPercent(result.value);
}

/** Subscribes to battery notifications. Remove the subscription when the screen goes away. */
export function watchBattery(device: Device, listener: (percent: number) => void): Subscription {
  return device.monitorCharacteristicForService(BATTERY.service, BATTERY.level, (error, characteristic) => {
    if (error) return; // the connection dropped: onDisconnected handles that
    const percent = batteryPercent(characteristic?.value ?? null);
    if (percent !== null) listener(percent);
  });
}

/** A short Turkish sentence for the user instead of the library's English error. */
export function describeError(error: BleError | Error): string {
  if (error instanceof BleError) {
    switch (error.errorCode) {
      case BleErrorCode.BluetoothPoweredOff:
        return "Bluetooth kapalı. Telefonun Bluetooth'unu aç.";
      case BleErrorCode.BluetoothUnauthorized:
        return 'Bluetooth izni verilmedi. Ayarlar > Uygulamalar > PixelCharm > İzinler.';
      case BleErrorCode.DeviceDisconnected:
        return 'Bağlantı koptu.';
      case BleErrorCode.OperationCancelled:
        return 'İşlem iptal edildi.';
      case BleErrorCode.OperationTimedOut:
        return 'Cihaz cevap vermedi. Yakın mı, açık mı?';
      case BleErrorCode.DeviceConnectionFailed:
        return 'Bağlanılamadı. Cihaz başka bir telefona bağlı olabilir.';
    }
  }
  return error.message;
}
