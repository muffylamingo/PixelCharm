// The frame around every screen: the shared keychain connection and three tabs.
// expo-router turns each file in this folder into a screen: index.tsx is "Cihaz", themes.tsx "Temalar",
// on-device.tsx "Cihazdakiler".
import { Tabs } from 'expo-router';
import { StatusBar } from 'expo-status-bar';
import { Text } from 'react-native';

import { DeviceProvider } from '@/state/DeviceContext';
import { useColors } from '@/ui/theme';

function TabIcon({ emoji, focused }: { emoji: string; focused: boolean }) {
  return <Text style={{ fontSize: 20, opacity: focused ? 1 : 0.5 }}>{emoji}</Text>;
}

export default function RootLayout() {
  const colors = useColors();
  return (
    <DeviceProvider>
      <StatusBar style="auto" />
      <Tabs
        screenOptions={{
          headerStyle: { backgroundColor: colors.card },
          headerTintColor: colors.text,
          sceneStyle: { backgroundColor: colors.background },
          tabBarStyle: { backgroundColor: colors.card, borderTopColor: colors.border },
          tabBarActiveTintColor: colors.accent,
          tabBarInactiveTintColor: colors.muted,
        }}
      >
        <Tabs.Screen
          name="index"
          options={{ title: 'Cihaz', tabBarIcon: ({ focused }) => <TabIcon emoji="📡" focused={focused} /> }}
        />
        <Tabs.Screen
          name="themes"
          options={{ title: 'Temalar', tabBarIcon: ({ focused }) => <TabIcon emoji="🖼️" focused={focused} /> }}
        />
        <Tabs.Screen
          name="on-device"
          options={{ title: 'Cihazdakiler', tabBarIcon: ({ focused }) => <TabIcon emoji="📦" focused={focused} /> }}
        />
      </Tabs>
    </DeviceProvider>
  );
}
