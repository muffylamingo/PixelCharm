# App

The PixelCharm phone app: finds the keychain over Bluetooth Low Energy, connects and (from task 2.8 on) sends it themes. React Native with [Expo](https://expo.dev) SDK 58 and TypeScript, Android first.

Status (task 2.6): scans for keychains, connects with an MTU of 247 and shows the firmware version, model, MTU and the battery level, which updates live through BLE notifications.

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

> **Windows: build the native part from a short folder.** The native C++ build (react-native-reanimated, pulled in by expo-router) fails with `ninja: error: mkdir(...): No such file or directory` when the project lives in a long folder: the project's path appears twice in the object file paths, which then pass Windows' 260-character limit. A drive mapping (`subst`) doesn't help, because Node resolves it back to the long path. What works is a second checkout in a short folder, used only for native builds:
> ```powershell
> git worktree add --detach C:\pcb      # once; later: git -C C:\pcb checkout --detach <branch>
> cd C:\pcb\app; npm ci; npm run android -- --no-bundler
> ```
> Then run Metro from your usual folder (`npm start`): the development build loads the JavaScript from there. Only a native change (a new native library, `app.json`) needs another build in `C:\pcb`. The first build downloads the Android build tools and takes a while; later ones are quick. After that, `npm start` is enough as long as the native part doesn't change (a new native library or a change in `app.json` needs `npm run android` again).

## Checks

```powershell
npm run typecheck   # TypeScript
npm run doctor      # Expo's project checks
```

## How the code is organised

```
src/
├── app/                 screens (expo-router: each file is a screen)
│   ├── _layout.tsx      the frame: title bar + the shared connection
│   ├── index.tsx        "Cihazlar": scan and connect
│   └── device.tsx       the connected keychain: firmware, MTU, battery
├── ble/                 everything Bluetooth; screens never touch react-native-ble-plx directly
│   ├── uuids.ts         service and characteristic UUIDs, as in docs/protocol.md
│   ├── pixelcharm.ts    scan, connect, read device info, watch the battery, Turkish error texts
│   ├── permissions.ts   Android's Bluetooth permissions
│   └── base64.ts        ble-plx's base64 values <-> bytes
├── state/
│   └── DeviceContext.tsx  the connected keychain, shared by the screens
└── ui/
    └── theme.ts         light and dark colours
```

`android/` and `ios/` are not in git: `expo prebuild` makes them from `app.json` and the libraries' config plugins (the Bluetooth permissions come from react-native-ble-plx's plugin), so they can always be made again.

The protocol layer (`src/protocol/`, building and reading the messages, with tests against [`docs/protocol-test-vectors.json`](../docs/protocol-test-vectors.json)) comes in task 2.7.
