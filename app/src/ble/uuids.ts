// The Bluetooth addresses of what the keychain offers. The same numbers as docs/protocol.md and
// firmware/src/ble/ble_link.h: if one side changes, the other must too.

/** Standard 16-bit UUIDs (assigned by the Bluetooth SIG) written out in full, the form every phone accepts. */
function standard(short: string): string {
  return `0000${short.toLowerCase()}-0000-1000-8000-00805f9b34fb`;
}

export const DEVICE_INFORMATION = {
  service: standard('180A'),
  manufacturer: standard('2A29'),
  model: standard('2A24'),
  firmware: standard('2A26'),
};

export const BATTERY = {
  service: standard('180F'),
  level: standard('2A19'),
};

/** Our own service: commands in (control), file pieces in (data), replies and events out (status). */
export const PIXELCHARM = {
  service: 'a8cf0001-90ff-4289-a952-96f6af47e3b5',
  control: 'a8cf0002-90ff-4289-a952-96f6af47e3b5',
  data: 'a8cf0003-90ff-4289-a952-96f6af47e3b5',
  status: 'a8cf0004-90ff-4289-a952-96f6af47e3b5',
};

/** The MTU we ask for after connecting; the firmware asks for the same (docs/protocol.md). */
export const PREFERRED_MTU = 247;
