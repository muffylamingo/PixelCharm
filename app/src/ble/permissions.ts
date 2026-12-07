// Android asks the user before an app may use Bluetooth. Which permission depends on the Android version:
//   Android 12 and later (API 31+): "Nearby devices" = BLUETOOTH_SCAN + BLUETOOTH_CONNECT. Thanks to
//     neverForLocation in app.json, scanning does not need the location permission.
//   Android 11 and earlier: scanning needs ACCESS_FINE_LOCATION, because BLE scans can reveal where you are.
// iPhone asks by itself the first time Bluetooth is used, with the text from app.json.
import { PermissionsAndroid, Platform } from 'react-native';

export async function requestBluetoothPermissions(): Promise<boolean> {
  if (Platform.OS !== 'android') return true;

  if (Platform.Version >= 31) {
    const results = await PermissionsAndroid.requestMultiple([
      PermissionsAndroid.PERMISSIONS.BLUETOOTH_SCAN,
      PermissionsAndroid.PERMISSIONS.BLUETOOTH_CONNECT,
    ]);
    return Object.values(results).every((result) => result === PermissionsAndroid.RESULTS.GRANTED);
  }

  const result = await PermissionsAndroid.request(PermissionsAndroid.PERMISSIONS.ACCESS_FINE_LOCATION);
  return result === PermissionsAndroid.RESULTS.GRANTED;
}
