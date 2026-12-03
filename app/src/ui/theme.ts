// Colours for light and dark mode, picked by the phone's setting
import { useColorScheme } from 'react-native';

const light = {
  background: '#F5F6FA',
  card: '#FFFFFF',
  text: '#15171C',
  muted: '#6B7080',
  accent: '#2E6EE6', // the same blue as the Bluetooth badge on the keychain's screen
  danger: '#D93A3A',
  border: '#E1E4EC',
};

const dark: typeof light = {
  background: '#0F1115',
  card: '#1A1D24',
  text: '#F2F3F7',
  muted: '#9AA0AE',
  accent: '#5B8EF0',
  danger: '#F06262',
  border: '#2A2E38',
};

export type Colors = typeof light;

export function useColors(): Colors {
  return useColorScheme() === 'dark' ? dark : light;
}
