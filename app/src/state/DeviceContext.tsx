// The connected keychain and what we know about it, shared by every screen (React context: the party's shared stash).
// Connecting, disconnecting and every command go through here, so a dropped connection is noticed in one place and
// all tabs see the same theme list and active theme.
import { createContext, ReactNode, useCallback, useContext, useEffect, useMemo, useState } from 'react';
import type { Device } from 'react-native-ble-plx';

import { PixelCharmClient } from '@/ble/client';
import { connect, describeError, disconnect, FoundDevice, onDisconnected } from '@/ble/pixelcharm';
import type { InfoReply, ThemeEntry } from '@/protocol';
import { readAssetBytes, SampleTheme } from '@/themes/samples';

type DeviceContextValue = {
  /** The keychain we are connected to, or null */
  device: Device | null;
  /** The id of the keychain we are connecting to right now, or null */
  connectingId: string | null;
  /** The last connection problem, in Turkish, or null */
  error: string | null;
  connectTo: (found: FoundDevice) => Promise<boolean>;
  disconnectNow: () => Promise<void>;
  clearError: () => void;

  /** INFO: firmware, free space, theme count (null until it came) */
  info: InfoReply | null;
  /** LIST: the themes on the keychain (null until it came) */
  themes: ThemeEntry[] | null;
  /** The theme on the keychain's screen; follows ACTIVE_CHANGED, so also the keychain's own buttons */
  activeId: string | null;
  /** Asks INFO and LIST again */
  refresh: () => Promise<void>;
  setActive: (id: string) => Promise<void>;
  deleteTheme: (id: string) => Promise<void>;
  /** Thumbnail, then the picture, then makes it active. progress goes from 0 to 1. */
  uploadSample: (theme: SampleTheme, onProgress: (progress: number) => void) => Promise<void>;
};

const DeviceContext = createContext<DeviceContextValue | null>(null);

export function DeviceProvider({ children }: { children: ReactNode }) {
  const [device, setDevice] = useState<Device | null>(null);
  const [connectingId, setConnectingId] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [client, setClient] = useState<PixelCharmClient | null>(null);
  const [info, setInfo] = useState<InfoReply | null>(null);
  const [themes, setThemes] = useState<ThemeEntry[] | null>(null);
  const [activeId, setActiveId] = useState<string | null>(null);

  // While connected: one protocol client, the first INFO and LIST, and ACTIVE_CHANGED followed. The cleanup closes
  // the client and the drop listener when the device changes or goes: nothing is left behind.
  useEffect(() => {
    if (!device) return;
    const newClient = new PixelCharmClient(device);
    setClient(newClient);
    const stopListening = newClient.onEvent((event) => {
      if (event.event === 'ACTIVE_CHANGED') setActiveId(event.id);
    });
    (async () => {
      try {
        const [newInfo, newThemes] = [await newClient.info(), await newClient.list()];
        setInfo(newInfo);
        setActiveId(newInfo.activeId);
        setThemes(newThemes);
      } catch (e) {
        setError(describeError(e as Error));
      }
    })();
    const dropped = onDisconnected(device.id, () => {
      setDevice(null);
      setError('Bağlantı koptu.');
    });
    return () => {
      stopListening();
      dropped.remove();
      newClient.close();
      setClient(null);
      setInfo(null);
      setThemes(null);
      setActiveId(null);
    };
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

  const refresh = useCallback(async () => {
    if (!client) return;
    const newInfo = await client.info();
    setInfo(newInfo);
    setActiveId(newInfo.activeId);
    setThemes(await client.list());
  }, [client]);

  const setActive = useCallback(
    async (id: string) => {
      if (!client) throw new Error('Bağlı değil.');
      await client.setActive(id); // the screen follows through ACTIVE_CHANGED
    },
    [client],
  );

  const deleteTheme = useCallback(
    async (id: string) => {
      if (!client) throw new Error('Bağlı değil.');
      await client.deleteTheme(id);
      await refresh();
    },
    [client, refresh],
  );

  const uploadSample = useCallback(
    async (theme: SampleTheme, onProgress: (progress: number) => void) => {
      if (!client) throw new Error('Bağlı değil.');
      const thumbnail = await readAssetBytes(theme.thumbnail);
      const picture = await readAssetBytes(theme.picture);
      const total = thumbnail.length + picture.length;
      // The thumbnail first: the picture's END adds the theme to the menu, and the menu wants its thumbnail
      await client.upload(thumbnail, { fileType: 'thumbnail', id: theme.id, name: '' }, (n) => onProgress(n / total));
      await client.upload(picture, { fileType: theme.fileType, id: theme.id, name: theme.name }, (n) =>
        onProgress((thumbnail.length + n) / total),
      );
      await client.setActive(theme.id);
      await refresh();
    },
    [client, refresh],
  );

  const value = useMemo(
    () => ({
      device,
      connectingId,
      error,
      connectTo,
      disconnectNow,
      clearError,
      info,
      themes,
      activeId,
      refresh,
      setActive,
      deleteTheme,
      uploadSample,
    }),
    [device, connectingId, error, connectTo, disconnectNow, clearError, info, themes, activeId, refresh, setActive, deleteTheme, uploadSample],
  );
  return <DeviceContext.Provider value={value}>{children}</DeviceContext.Provider>;
}

export function useDevice(): DeviceContextValue {
  const value = useContext(DeviceContext);
  if (!value) throw new Error('useDevice must be used inside <DeviceProvider>');
  return value;
}
