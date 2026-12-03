// The frame around every screen: the shared keychain connection and the title bar.
// expo-router turns each file in this folder into a screen: index.tsx is "/", device.tsx is "/device".
import { Stack } from 'expo-router';
import { StatusBar } from 'expo-status-bar';

import { DeviceProvider } from '@/state/DeviceContext';
import { useColors } from '@/ui/theme';

export default function RootLayout() {
  const colors = useColors();
  return (
    <DeviceProvider>
      <StatusBar style="auto" />
      <Stack
        screenOptions={{
          headerStyle: { backgroundColor: colors.card },
          headerTintColor: colors.text,
          contentStyle: { backgroundColor: colors.background },
        }}
      >
        <Stack.Screen name="index" options={{ title: 'Cihazlar' }} />
        <Stack.Screen name="device" options={{ title: 'PixelCharm' }} />
      </Stack>
    </DeviceProvider>
  );
}
