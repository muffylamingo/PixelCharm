// The connected keychain, shared by every screen (React context: the party's shared stash).
// Connecting and disconnecting happen here, so a dropped connection is noticed in one place.
import { createContext, ReactNode, useCallback, useContext, useEffect, useMemo, useState } from 'react';
import type { Device } from 'react-native-ble-plx';

import { connect, describeError, disconnect, FoundDevice, onDisconnected } from '@/ble/pixelcharm';

type DeviceContextValue = {
  /** The keychain we are connected to, or null */
  device: Device | null;
  /** The id of the keychain we are connecting to right now, or null */
  connectingId: string | null;
  /** The last thing that went wrong, in Turkish, or null */
  error: string | null;
  connectTo: (found: FoundDevice) => Promise<boolean>;
  disconnectNow: () => Promise<void>;
  clearError: () => void;
};

const DeviceContext = createContext<DeviceContextValue | null>(null);

export function DeviceProvider({ children }: { children: ReactNode }) {
  const [device, setDevice] = useState<Device | null>(null);
  const [connectingId, setConnectingId] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  // While connected, listen for the connection dropping (out of range, keychain switched off).
  // The cleanup removes the listener when the device changes: no listener is left behind.
  useEffect(() => {
    if (!device) return;
    const subscription = onDisconnected(device.id, () => {
      setDevice(null);
      setError('Bağlantı koptu.');
    });
    return () => subscription.remove();
  }, [device]);

  const connectTo = useCallback(async (found: FoundDevice) => {
    setError(null);
    setConnectingId(found.id);
    try {
      setDevice(await connect(found.id));
      return true;
    } catch (e) {
      setError(describeError(e as Error));
      return false;
    } finally {
      setConnectingId(null);
    }
  }, []);

  const disconnectNow = useCallback(async () => {
    if (!device) return;
    const id = device.id;
    setDevice(null); // first, so the drop listener above is removed and doesn't report an error
    await disconnect(id);
  }, [device]);

  const clearError = useCallback(() => setError(null), []);

  const value = useMemo(
    () => ({ device, connectingId, error, connectTo, disconnectNow, clearError }),
    [device, connectingId, error, connectTo, disconnectNow, clearError],
  );
  return <DeviceContext.Provider value={value}>{children}</DeviceContext.Provider>;
}

export function useDevice(): DeviceContextValue {
  const value = useContext(DeviceContext);
  if (!value) throw new Error('useDevice must be used inside <DeviceProvider>');
  return value;
}
