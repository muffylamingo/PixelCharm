// The connected keychain: what it is, its firmware, the agreed MTU and its battery (live, via notify)
import { Redirect, router } from 'expo-router';
import { useEffect, useState } from 'react';
import { ActivityIndicator, Pressable, StyleSheet, Text, View } from 'react-native';

import { describeError, DeviceInfo, readBattery, readDeviceInfo, watchBattery } from '@/ble/pixelcharm';
import { useDevice } from '@/state/DeviceContext';
import { Colors, useColors } from '@/ui/theme';

export default function DeviceScreen() {
  const colors = useColors();
  const styles = makeStyles(colors);
  const { device, disconnectNow } = useDevice();

  const [info, setInfo] = useState<DeviceInfo | null>(null);
  const [battery, setBattery] = useState<number | null>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    if (!device) return;
    let active = true; // reads that finish after the screen closed must not set state any more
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
    // otherwise the subscription would outlive the screen (a leak, like the GIF in task 2.4).
    const subscription = watchBattery(device, setBattery);
    return () => {
      active = false;
      subscription.remove();
    };
  }, [device]);

  // The connection dropped (or was never there): back to the list, which shows why
  if (!device) return <Redirect href="/" />;

  async function leave() {
    await disconnectNow();
    router.back();
  }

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

      <Pressable style={({ pressed }) => [styles.button, pressed && styles.buttonPressed]} onPress={leave}>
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
