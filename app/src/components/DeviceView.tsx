// The connected keychain: what it is, its firmware, the agreed MTU and its battery (live, via notify).
// Shown by the "Cihazlar" screen while a keychain is connected; when the connection goes, the screen shows the list
// again by itself, because what it shows is decided by the connection state (no navigation to undo).
import { useFocusEffect } from 'expo-router';
import { useCallback, useEffect, useState } from 'react';
import { ActivityIndicator, BackHandler, Pressable, StyleSheet, Text, View } from 'react-native';
import type { Device } from 'react-native-ble-plx';

import { describeError, DeviceInfo, readBattery, readDeviceInfo, watchBattery } from '@/ble/pixelcharm';
import { useDevice } from '@/state/DeviceContext';
import { Colors, useColors } from '@/ui/theme';

type Props = {
  device: Device;
  onDisconnect: () => void;
};

export function DeviceView({ device, onDisconnect }: Props) {
  const colors = useColors();
  const styles = makeStyles(colors);

  const [info, setInfo] = useState<DeviceInfo | null>(null);
  const [battery, setBattery] = useState<number | null>(null);
  const [error, setError] = useState<string | null>(null);
  // Our own protocol (INFO, and ACTIVE_CHANGED for the keychain's own buttons), kept by DeviceContext
  const { info: keychain, activeId, error: protocolError } = useDevice();

  useEffect(() => {
    let active = true; // reads that finish after the view closed must not set state any more
    (async () => {
      try {
        const deviceInfo = await readDeviceInfo(device);
        const percent = await readBattery(device);
        if (!active) return;
        setInfo(deviceInfo);
        setBattery(percent);
      } catch (e) {
        if (active) setError(describeError(e as Error));
      }
    })();
    // Notify: the keychain tells us when the battery changes, we don't keep asking. The cleanup unsubscribes,
    // otherwise the subscription would outlive the view (a leak, like the GIF in task 2.4).
    const subscription = watchBattery(device, setBattery);
    return () => {
      active = false;
      subscription.remove();
    };
  }, [device]);

  // The phone's back button disconnects instead of leaving the app, but only while this tab is on screen
  // (the other tabs stay mounted in the background; there, back should just go back)
  useFocusEffect(
    useCallback(() => {
      const subscription = BackHandler.addEventListener('hardwareBackPress', () => {
        onDisconnect();
        return true; // handled
      });
      return () => subscription.remove();
    }, [onDisconnect]),
  );

  return (
    <View style={styles.screen}>
      <View style={styles.card}>
        <Text style={styles.title}>{device.localName ?? device.name ?? 'PixelCharm'}</Text>
        <Text style={styles.muted}>{device.id}</Text>
      </View>

      <View style={styles.card}>
        <Text style={styles.label}>Pil</Text>
        <Text style={styles.big}>{battery === null ? '…' : `%${battery}`}</Text>
        <Text style={styles.muted}>Prototipte sabit %100, gerçek ölçüm Faz 4'te</Text>
      </View>

      <View style={styles.card}>
        {keychain ? (
          <>
            <Row label="Aktif tema" value={activeId ?? '?'} styles={styles} />
            <Row label="Tema sayısı" value={String(keychain.themeCount)} styles={styles} />
            <Row
              label="Boş alan"
              value={`${Math.round(keychain.freeBytes / 1024)} / ${Math.round(keychain.totalBytes / 1024)} KB`}
              styles={styles}
            />
            <Row label="Protokol" value={`v${keychain.protocolVersion}`} styles={styles} />
          </>
        ) : protocolError ? (
          <Text style={styles.error}>{protocolError}</Text>
        ) : (
          <>
            <ActivityIndicator color={colors.accent} />
            <Text style={styles.muted}>
              İlk bağlantıda telefon bir kod sorar: anahtarlıkta A ve B&apos;ye birlikte 3 sn bas, ekranda çıkan 6 haneli
              kodu gir.
            </Text>
          </>
        )}
      </View>

      <View style={styles.card}>
        {info ? (
          <>
            <Row label="Firmware" value={info.firmware} styles={styles} />
            <Row label="Model" value={info.model} styles={styles} />
            <Row label="Üretici" value={info.manufacturer} styles={styles} />
            <Row label="MTU" value={`${device.mtu} bayt`} styles={styles} />
          </>
        ) : error ? (
          <Text style={styles.error}>{error}</Text>
        ) : (
          <ActivityIndicator color={colors.accent} />
        )}
      </View>

      <Pressable style={({ pressed }) => [styles.button, pressed && styles.buttonPressed]} onPress={onDisconnect}>
        <Text style={styles.buttonText}>Bağlantıyı kes</Text>
      </Pressable>
    </View>
  );
}

function Row({ label, value, styles }: { label: string; value: string; styles: ReturnType<typeof makeStyles> }) {
  return (
    <View style={styles.row}>
      <Text style={styles.label}>{label}</Text>
      <Text style={styles.value}>{value}</Text>
    </View>
  );
}

function makeStyles(colors: Colors) {
  return StyleSheet.create({
    screen: { flex: 1, padding: 16, gap: 12 },
    card: {
      backgroundColor: colors.card,
      borderColor: colors.border,
      borderWidth: 1,
      borderRadius: 12,
      padding: 16,
      gap: 8,
    },
    title: { color: colors.text, fontSize: 20, fontWeight: '700' },
    muted: { color: colors.muted, fontSize: 12 },
    label: { color: colors.muted, fontSize: 14 },
    big: { color: colors.text, fontSize: 36, fontWeight: '700' },
    row: { flexDirection: 'row', justifyContent: 'space-between' },
    value: { color: colors.text, fontSize: 14, fontWeight: '600' },
    error: { color: colors.danger },
    button: { borderColor: colors.danger, borderWidth: 1, borderRadius: 12, paddingVertical: 14, alignItems: 'center' },
    buttonPressed: { opacity: 0.6 },
    buttonText: { color: colors.danger, fontSize: 16, fontWeight: '600' },
  });
}
