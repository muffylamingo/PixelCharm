// "Cihazlar": scan for keychains nearby and connect to one. While one is connected, this screen shows it instead
// of the list. What it shows follows the connection state (UI = f(state)): when the connection drops, the list is
// back by itself, with nothing to navigate back from.
import { Stack } from 'expo-router';
import { useEffect, useRef, useState } from 'react';
import { ActivityIndicator, FlatList, Pressable, StyleSheet, Text, View } from 'react-native';
import { State } from 'react-native-ble-plx';

import { requestBluetoothPermissions } from '@/ble/permissions';
import { FoundDevice, scanForPixelCharms, watchBluetoothState } from '@/ble/pixelcharm';
import { DeviceView } from '@/components/DeviceView';
import { useDevice } from '@/state/DeviceContext';
import { Colors, useColors } from '@/ui/theme';

const SCAN_SECONDS = 10;

export default function DevicesScreen() {
  const colors = useColors();
  const styles = makeStyles(colors);
  const { device, connectTo, disconnectNow, connectingId, error, clearError } = useDevice();

  const [bluetooth, setBluetooth] = useState<State>(State.Unknown);
  const [scanning, setScanning] = useState(false);
  const [found, setFound] = useState<FoundDevice[]>([]);
  const [scanError, setScanError] = useState<string | null>(null);
  const stopScanRef = useRef<(() => void) | null>(null);

  // Follow the phone's Bluetooth switch; stop any scan when the screen goes away
  useEffect(() => {
    const subscription = watchBluetoothState(setBluetooth);
    return () => {
      subscription.remove();
      stopScanRef.current?.();
    };
  }, []);

  function stopScan() {
    stopScanRef.current?.();
    stopScanRef.current = null;
    setScanning(false);
  }

  async function startScan() {
    clearError();
    setScanError(null);
    if (!(await requestBluetoothPermissions())) {
      setScanError('Bluetooth izni olmadan cihaz aranamaz.');
      return;
    }
    if (bluetooth !== State.PoweredOn) {
      setScanError("Bluetooth kapalı. Telefonun Bluetooth'unu aç.");
      return;
    }
    setFound([]);
    setScanning(true);
    const stop = scanForPixelCharms(
      (device) =>
        // The same keychain is heard many times: keep one row per id, with the latest signal strength
        setFound((list) => [...list.filter((d) => d.id !== device.id), device].sort((a, b) => (b.rssi ?? -999) - (a.rssi ?? -999))),
      (message) => {
        setScanError(message);
        stopScan();
      },
    );
    stopScanRef.current = stop;
    setTimeout(() => {
      if (stopScanRef.current === stop) stopScan();
    }, SCAN_SECONDS * 1000);
  }

  async function choose(found: FoundDevice) {
    stopScan();
    await connectTo(found); // on success the context has a device, and this screen shows it
  }

  if (device) {
    return (
      <>
        <Stack.Screen options={{ title: 'PixelCharm' }} />
        <DeviceView device={device} onDisconnect={disconnectNow} />
      </>
    );
  }

  const message = error ?? scanError;
  return (
    <View style={styles.screen}>
      <Stack.Screen options={{ title: 'Cihazlar' }} />
      <Text style={styles.status}>
        {bluetooth === State.PoweredOn ? 'Bluetooth açık' : bluetooth === State.PoweredOff ? 'Bluetooth kapalı' : 'Bluetooth durumu: ' + bluetooth}
      </Text>

      <Pressable
        style={({ pressed }) => [styles.button, (scanning || pressed) && styles.buttonDim]}
        onPress={scanning ? stopScan : startScan}
      >
        {scanning && <ActivityIndicator color="#FFFFFF" />}
        <Text style={styles.buttonText}>{scanning ? 'Aranıyor… (durdur)' : 'PixelCharm ara'}</Text>
      </Pressable>

      {message && <Text style={styles.error}>{message}</Text>}

      <FlatList
        data={found}
        keyExtractor={(device) => device.id}
        contentContainerStyle={styles.list}
        ListEmptyComponent={
          <Text style={styles.empty}>
            {scanning ? 'Yakındaki anahtarlıklar aranıyor…' : 'Henüz cihaz yok. Anahtarlığın açık ve yakında olsun, sonra "PixelCharm ara".'}
          </Text>
        }
        renderItem={({ item }) => (
          <Pressable
            style={({ pressed }) => [styles.row, pressed && styles.rowPressed]}
            disabled={connectingId !== null}
            onPress={() => choose(item)}
          >
            <View style={styles.rowText}>
              <Text style={styles.name}>{item.name}</Text>
              <Text style={styles.detail}>
                {item.id} · {item.rssi ?? '?'} dBm
              </Text>
            </View>
            {connectingId === item.id ? <ActivityIndicator color={colors.accent} /> : <Text style={styles.connect}>Bağlan</Text>}
          </Pressable>
        )}
      />
    </View>
  );
}

function makeStyles(colors: Colors) {
  return StyleSheet.create({
    screen: { flex: 1, padding: 16, gap: 12 },
    status: { color: colors.muted, fontSize: 14 },
    button: {
      flexDirection: 'row',
      justifyContent: 'center',
      alignItems: 'center',
      gap: 8,
      backgroundColor: colors.accent,
      borderRadius: 12,
      paddingVertical: 14,
    },
    buttonDim: { opacity: 0.75 },
    buttonText: { color: '#FFFFFF', fontSize: 16, fontWeight: '600' },
    error: { color: colors.danger, fontSize: 14 },
    list: { gap: 8, paddingBottom: 24 },
    empty: { color: colors.muted, textAlign: 'center', marginTop: 32, lineHeight: 20 },
    row: {
      flexDirection: 'row',
      alignItems: 'center',
      backgroundColor: colors.card,
      borderColor: colors.border,
      borderWidth: 1,
      borderRadius: 12,
      padding: 14,
    },
    rowPressed: { opacity: 0.7 },
    rowText: { flex: 1, gap: 2 },
    name: { color: colors.text, fontSize: 16, fontWeight: '600' },
    detail: { color: colors.muted, fontSize: 12 },
    connect: { color: colors.accent, fontWeight: '600' },
  });
}
