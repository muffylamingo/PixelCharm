// "Cihazdakiler": the themes on the keychain (LIST). Tap one to show it; the bin deletes it (DELETE), after asking.
// The face and the d20 are drawn by code and can't be deleted.
import { useState } from 'react';
import { Alert, FlatList, Pressable, RefreshControl, StyleSheet, Text, View } from 'react-native';

import { describeResult, ProtocolError } from '@/ble/client';
import { describeError } from '@/ble/pixelcharm';
import { NotConnected } from '@/components/NotConnected';
import { isBuiltIn, ThemeEntry } from '@/protocol';
import { useDevice } from '@/state/DeviceContext';
import { Colors, useColors } from '@/ui/theme';

const TYPE_ICONS: Record<string, string> = { face: '😊', dice: '🎲', picture: '🖼️', gif: '🎞️' };

export default function OnDeviceScreen() {
  const colors = useColors();
  const styles = makeStyles(colors);
  const { device, info, themes, activeId, refresh, setActive, deleteTheme } = useDevice();
  const [refreshing, setRefreshing] = useState(false);
  const [busyId, setBusyId] = useState<string | null>(null);
  const [message, setMessage] = useState<string | null>(null);

  if (!device) return <NotConnected />;

  async function run(id: string, action: () => Promise<void>) {
    setMessage(null);
    setBusyId(id);
    try {
      await action();
    } catch (e) {
      setMessage(e instanceof ProtocolError ? describeResult(e.result, e.command) : describeError(e as Error));
    } finally {
      setBusyId(null);
    }
  }

  function askToDelete(theme: ThemeEntry) {
    Alert.alert(`"${theme.name}" silinsin mi?`, 'Anahtarlıktan silinir. Temalar sekmesinden tekrar gönderebilirsin.', [
      { text: 'Vazgeç', style: 'cancel' },
      { text: 'Sil', style: 'destructive', onPress: () => run(theme.id, () => deleteTheme(theme.id)) },
    ]);
  }

  async function onRefresh() {
    setRefreshing(true);
    await run('', refresh);
    setRefreshing(false);
  }

  return (
    <FlatList
      data={themes ?? []}
      keyExtractor={(theme) => theme.id}
      contentContainerStyle={styles.list}
      refreshControl={<RefreshControl refreshing={refreshing} onRefresh={onRefresh} />}
      ListHeaderComponent={
        <View style={styles.header}>
          {info && (
            <Text style={styles.space}>
              {themes?.length ?? info.themeCount} tema · {Math.round(info.freeBytes / 1024)} KB boş /{' '}
              {Math.round(info.totalBytes / 1024)} KB
            </Text>
          )}
          <Text style={styles.hint}>Dokun: anahtarlıkta aç · 🗑️: sil · aşağı çek: yenile</Text>
          {message && <Text style={styles.message}>{message}</Text>}
        </View>
      }
      ListEmptyComponent={<Text style={styles.hint}>{themes ? 'Anahtarlıkta tema yok.' : 'Liste yükleniyor…'}</Text>}
      renderItem={({ item }) => {
        const isActive = item.id === activeId;
        return (
          <Pressable
            style={({ pressed }) => [styles.row, isActive && styles.rowActive, pressed && styles.pressed]}
            disabled={busyId !== null}
            onPress={() => run(item.id, () => setActive(item.id))}
          >
            <Text style={styles.icon}>{TYPE_ICONS[item.type] ?? '❔'}</Text>
            <View style={styles.texts}>
              <Text style={styles.name}>{item.name}</Text>
              <Text style={styles.id}>
                {item.id}
                {isActive ? '  ·  ✅ açık' : ''}
                {busyId === item.id ? '  ·  …' : ''}
              </Text>
            </View>
            {!isBuiltIn(item.id) && (
              <Pressable hitSlop={12} disabled={busyId !== null} onPress={() => askToDelete(item)}>
                <Text style={styles.bin}>🗑️</Text>
              </Pressable>
            )}
          </Pressable>
        );
      }}
    />
  );
}

function makeStyles(colors: Colors) {
  return StyleSheet.create({
    list: { padding: 16, gap: 8 },
    header: { gap: 6, marginBottom: 8 },
    space: { color: colors.text, fontSize: 15, fontWeight: '600' },
    hint: { color: colors.muted, fontSize: 13 },
    message: { color: colors.danger, fontSize: 14 },
    row: {
      flexDirection: 'row',
      alignItems: 'center',
      gap: 12,
      backgroundColor: colors.card,
      borderColor: colors.border,
      borderWidth: 1,
      borderRadius: 12,
      padding: 12,
    },
    rowActive: { borderColor: colors.accent, borderWidth: 2 },
    pressed: { opacity: 0.7 },
    icon: { fontSize: 24 },
    texts: { flex: 1, gap: 2 },
    name: { color: colors.text, fontSize: 16, fontWeight: '600' },
    id: { color: colors.muted, fontSize: 12 },
    bin: { fontSize: 20 },
  });
}
