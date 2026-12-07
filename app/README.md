# App

The PixelCharm phone app: finds the keychain over Bluetooth Low Energy, connects and (from task 2.8 on) sends it themes. React Native with [Expo](https://expo.dev) SDK 58 and TypeScript, Android first.

Status (tasks 2.6–2.9), in three tabs:

- **Cihaz:** scans for keychains, connects with an MTU of 247 and shows the firmware version, model, MTU, the battery level (live, through BLE notifications), free space and the active theme, which follows the keychain's own buttons too (ACTIVE_CHANGED).
- **Temalar:** the sample themes that come with the app. Tap one: its thumbnail and picture are uploaded with a progress bar (flow control: at most 8 KB ahead of the keychain), then it becomes the active theme.
- **Cihazdakiler:** every theme on the keychain (LIST). Tap to show it, the bin deletes it after asking; the face and the d20 can't be deleted.
- **Pairing (task 2.9):** the keychain only talks to a paired phone. The first time, Android asks for a code: hold A and B on the keychain for 3 s and type the six digits it shows. After that the phone connects without a code. If the keychain sends the phone away before answering, the app says how to pair (and to "forget" PixelCharm in the phone's Bluetooth settings if the keychain's pairings were deleted). The app has no pairing code of its own: react-native-ble-plx has no "pair" call, so it relies on Android starting the pairing when the keychain asks for it or refuses a write.

Tested on a Redmi Note 12 (Android 15) with the real keychain, including the keychain restarting while connected. Uploads from the phone run at 7–11 KB/s (one native call per 240-byte piece): fine for pictures, slow for a 1 MB GIF.

What the screen shows follows the connection state: while connected it shows the keychain, otherwise the list. There is no separate screen to navigate to and back from, so a dropped connection can't leave the navigation in a wrong place.

## Run it on a phone

Bluetooth needs a native module ([react-native-ble-plx](https://github.com/dotintent/react-native-ble-plx)), and **Expo Go doesn't have it**. The app runs as a *development build*: our own build of the native part, with the JavaScript served from the computer so changes show up on the phone at once.

Once, on the computer:

1. [Node.js](https://nodejs.org) 20 or later and [Android Studio](https://developer.android.com/studio) (it brings the Android SDK and Java).
2. On Windows, tell the tools where they are (PowerShell, then open a new terminal):
   ```powershell
   setx ANDROID_HOME "$env:LOCALAPPDATA\Android\Sdk"
   setx JAVA_HOME "C:\Program Files\Android\Android Studio\jbr"
   ```
3. In this folder: `npm install`

Once, on the phone (Android): Settings → About phone → tap *Build number* seven times → Developer options → **USB debugging** on. Connect it with a USB cable and allow the computer.

Then:

```powershell
npm run android
```

builds the development build, installs it and starts Metro. (No working USB port? Android 11+ can do the same over Wi-Fi: Developer options → *Wireless debugging* → pair with code, then `adb pair <ip:port>` and `adb connect <ip:port>`.)

- **Xiaomi / Redmi (HyperOS, MIUI):** installing from the computer fails with `INSTALL_FAILED_USER_RESTRICTED` unless *Install via USB* is on in Developer options, which needs a Mi account. Without one, copy the APK to the phone (`adb push android\app\build\outputs\apk\debug\app-debug.apk /sdcard/Download/`) and install it from the Files app.
- **Don't start Metro with `CI=1`.** In CI mode Metro doesn't watch the files: the phone keeps getting the code from when Metro started, and Fast Refresh silently does nothing.

> **Windows: turn on long paths.** The native C++ build (react-native-reanimated and react-native-gesture-handler, pulled in by expo-router) fails with `ninja: error: mkdir(...): No such file or directory`: its object file paths contain the project's path twice and reach ~300 characters, past Windows' 260-character limit. Even a short folder isn't enough, because the libraries' own folders are deep. Two things fix it:
> 1. Long path support, once, in an administrator PowerShell:
>    ```powershell
>    New-ItemProperty -Path "HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem" -Name LongPathsEnabled -Value 1 -PropertyType DWORD -Force
>    ```
> 2. A ninja that knows about long paths (1.12 or later). The Android SDK's CMake 3.22.1 comes with ninja 1.10.2: replace `%LOCALAPPDATA%\Android\Sdk\cmake\3.22.1\bin\ninja.exe` with `ninja.exe` from [ninja-win.zip](https://github.com/ninja-build/ninja/releases) (keep the old one as a backup).
>
> Then stop old Gradle daemons (`android\gradlew --stop`) and build again. A drive mapping (`subst`) does not help: Node resolves it back to the long path and Gradle sees the project in two places. The first build downloads the Android build tools and takes a while; later ones are quick. After that, `npm start` is enough as long as the native part doesn't change (a new native library or a change in `app.json` needs `npm run android` again).

## Checks

```powershell
npm test            # Jest: the protocol layer against docs/protocol-test-vectors.json
npm run typecheck   # TypeScript
npm run doctor      # Expo's project checks
```

On GitHub, [CI](../.github/workflows/ci.yml) runs `npm ci`, the type check and the tests on every push.

The tests in [`src/protocol/__tests__`](src/protocol/__tests__/protocol.test.ts) use the same examples as the firmware's tests: every message the app sends must come out of its encoders byte for byte, and every message the keychain sends must be read back into the same fields. If the two sides ever disagree, one of the two test runs fails.

## How the code is organised

```
src/
├── app/                 screens (expo-router: each file is a screen)
│   ├── _layout.tsx      the frame: three tabs + the shared connection
│   ├── index.tsx        "Cihaz": scan and connect; shows DeviceView while connected
│   ├── themes.tsx       "Temalar": the sample themes, upload with a progress bar
│   └── on-device.tsx    "Cihazdakiler": the keychain's themes, show or delete
├── components/
│   ├── DeviceView.tsx   the connected keychain: firmware, MTU, battery; back button disconnects
│   └── NotConnected.tsx "connect first" for the tabs that need a keychain
├── themes/
│   └── samples.ts       the themes bundled in assets/themes/ (made by tools/prepare_images.py)
├── protocol/            the bytes of docs/protocol.md, plain TypeScript with no Bluetooth in it (tested)
│   ├── codes.ts         opcodes, results, events, types: the numbers of firmware/src/ble/protocol.h
│   ├── bytes.ts         Writer and Reader (little-endian, length-prefixed ASCII strings)
│   ├── messages.ts      commands, file pieces, decoding replies and events
│   ├── crc32.ts         the upload checksum
│   └── text.ts          theme id and name rules, Turkish letters -> ASCII
├── ble/                 everything Bluetooth; screens never touch react-native-ble-plx directly
│   ├── uuids.ts         service and characteristic UUIDs, as in docs/protocol.md
│   ├── client.ts        commands (replies matched by request id), events, uploads with flow control
│   ├── pixelcharm.ts    scan, connect, read device info, watch the battery, Turkish error texts
│   ├── permissions.ts   Android's Bluetooth permissions
│   └── base64.ts        ble-plx's base64 values <-> bytes
├── state/
│   └── DeviceContext.tsx  the connected keychain, its themes and active theme, shared by the tabs
└── ui/
    └── theme.ts         light and dark colours
```

`android/` and `ios/` are not in git: `expo prebuild` makes them from `app.json` and the libraries' config plugins (the Bluetooth permissions come from react-native-ble-plx's plugin), so they can always be made again.
