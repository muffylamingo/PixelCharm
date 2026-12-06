// Shown on the tabs that need a keychain while none is connected
import { router } from 'expo-router';
import { Pressable, StyleSheet, Text, View } from 'react-native';

import { useColors } from '@/ui/theme';

export function NotConnected() {
  const colors = useColors();
  return (
    <View style={styles.box}>
      <Text style={[styles.text, { color: colors.muted }]}>Önce bir PixelCharm'a bağlan.</Text>
      <Pressable onPress={() => router.navigate('/')}>
        <Text style={[styles.link, { color: colors.accent }]}>📡 Cihaz sekmesine git</Text>
      </Pressable>
    </View>
  );
}

const styles = StyleSheet.create({
  box: { flex: 1, alignItems: 'center', justifyContent: 'center', gap: 12, padding: 24 },
  text: { fontSize: 15, textAlign: 'center' },
  link: { fontSize: 15, fontWeight: '600' },
});
