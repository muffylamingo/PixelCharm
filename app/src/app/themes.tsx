// "Temalar": the themes that come with the app. Tap one: if the keychain doesn't have it yet it is uploaded
// (thumbnail, then the picture, with a progress bar), then it becomes the active theme.
import { useState } from 'react';
import { FlatList, Image, Pressable, StyleSheet, Text, View } from 'react-native';

import { describeResult, ProtocolError } from '@/ble/client';
import { describeError } from '@/ble/pixelcharm';
import { NotConnected } from '@/components/NotConnected';
import { useDevice } from '@/state/DeviceContext';
import { SAMPLE_THEMES, SampleTheme } from '@/themes/samples';
import { Colors, useColors } from '@/ui/theme';

export default function ThemesScreen() {
  const colors = useColors();
  const styles = makeStyles(colors);
  const { device, themes, activeId, uploadSample, setActive } = useDevice();
  const [uploading, setUploading] = useState<{ id: string; progress: number } | null>(null);
  const [message, setMessage] = useState<string | null>(null);

  if (!device) return <NotConnected />;

  const onKeychain = new Set((themes ?? []).map((theme) => theme.id));

  async function choose(theme: SampleTheme) {
    if (uploading) return; // one upload at a time: the keychain would answer BUSY anyway
    setMessage(null);
    try {
      if (onKeychain.has(theme.id)) {
        await setActive(theme.id);
      } else {
        setUploading({ id: theme.id, progress: 0 });
        await uploadSample(theme, (progress) => setUploading({ id: theme.id, progress }));
        setMessage(`${theme.name} yüklendi ve anahtarlıkta açıldı.`);
      }
    } catch (e) {
      setMessage(e instanceof ProtocolError ? describeResult(e.result, e.command) : describeError(e as Error));
    } finally {
      setUploading(null);
    }
  }

  return (
    <FlatList
      data={SAMPLE_THEMES}
      keyExtractor={(theme) => theme.id}
      numColumns={2}
      contentContainerStyle={styles.list}
      columnWrapperStyle={styles.row}
      ListHeaderComponent={
        <View style={styles.header}>
          <Text style={styles.hint}>Bir temaya dokun: anahtarlıkta yoksa gönderilir, sonra ekranında açılır.</Text>
          {message && <Text style={styles.message}>{message}</Text>}
        </View>
      }
      renderItem={({ item }) => {
        const isUploading = uploading?.id === item.id;
        const isActive = activeId === item.id;
        return (
          <Pressable
            style={({ pressed }) => [styles.card, isActive && styles.cardActive, pressed && styles.pressed]}
            disabled={uploading !== null}
            onPress={() => choose(item)}
          >
            {/* GIFs show their (still) thumbnail; pictures show themselves */}
            <Image source={item.fileType === 'gif' ? item.thumbnail : item.picture} style={styles.picture} />
            <Text style={styles.name}>
              {item.name}
              {item.fileType === 'gif' ? '  🎞️' : ''}
            </Text>
            <Text style={styles.state}>
              {isUploading
                ? `Gönderiliyor… %${Math.round(uploading!.progress * 100)}`
                : isActive
                  ? '✅ Anahtarlıkta açık'
                  : onKeychain.has(item.id)
                    ? 'Anahtarlıkta var · dokun: aç'
                    : 'Dokun: gönder'}
            </Text>
            {isUploading && (
              <View style={styles.bar}>
                <View style={[styles.barFill, { width: `${Math.round(uploading!.progress * 100)}%` }]} />
              </View>
            )}
          </Pressable>
        );
      }}
    />
  );
}

function makeStyles(colors: Colors) {
  return StyleSheet.create({
    list: { padding: 16, gap: 12 },
    row: { gap: 12 },
    header: { gap: 8, marginBottom: 4 },
    hint: { color: colors.muted, fontSize: 13 },
    message: { color: colors.text, fontSize: 14, fontWeight: '600' },
    card: {
      flex: 1,
      backgroundColor: colors.card,
      borderColor: colors.border,
      borderWidth: 1,
      borderRadius: 12,
      padding: 10,
      gap: 6,
    },
    cardActive: { borderColor: colors.accent, borderWidth: 2 },
    pressed: { opacity: 0.7 },
    picture: { width: '100%', aspectRatio: 1, borderRadius: 8, backgroundColor: '#000' },
    name: { color: colors.text, fontSize: 15, fontWeight: '600' },
    state: { color: colors.muted, fontSize: 12 },
    bar: { height: 6, borderRadius: 3, backgroundColor: colors.border, overflow: 'hidden' },
    barFill: { height: 6, backgroundColor: colors.accent },
  });
}
