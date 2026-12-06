// The themes that come with the app: our own sample pictures (themes-sample/, free to use like the code), made
// 240x240 with a 64x64 thumbnail by tools/prepare_images.py into assets/themes/. Personal anime pictures never go
// here: the repo is public (PLAN.md, Ek C). From Phase 3 on, the user's own photos come from the phone's gallery.
import { Asset } from 'expo-asset';
import { File } from 'expo-file-system';

import type { FileTypeName } from '@/protocol';

export type SampleTheme = {
  id: string; // the theme id on the keychain (the file name without its extension)
  name: string; // what the keychain's menu shows
  fileType: Extract<FileTypeName, 'picture' | 'gif'>;
  picture: number; // require(...) of the 240x240 file
  thumbnail: number; // require(...) of the 64x64 JPEG
};

export const SAMPLE_THEMES: SampleTheme[] = [
  {
    id: '01_gece',
    name: 'Gece',
    fileType: 'picture',
    picture: require('../../assets/themes/01_gece.jpg'),
    thumbnail: require('../../assets/themes/thumbs/01_gece.jpg'),
  },
  {
    id: '02_gun_batimi',
    name: 'Gun Batimi',
    fileType: 'picture',
    picture: require('../../assets/themes/02_gun_batimi.jpg'),
    thumbnail: require('../../assets/themes/thumbs/02_gun_batimi.jpg'),
  },
  {
    id: '03_kalp',
    name: 'Kalp',
    fileType: 'picture',
    picture: require('../../assets/themes/03_kalp.jpg'),
    thumbnail: require('../../assets/themes/thumbs/03_kalp.jpg'),
  },
  {
    id: '04_maskot',
    name: 'Maskot',
    fileType: 'gif',
    picture: require('../../assets/themes/04_maskot.gif'),
    thumbnail: require('../../assets/themes/thumbs/04_maskot.jpg'),
  },
  {
    id: '05_retro',
    name: 'Retro',
    fileType: 'picture',
    picture: require('../../assets/themes/05_retro.jpg'),
    thumbnail: require('../../assets/themes/thumbs/05_retro.jpg'),
  },
];

/** The bytes of a file bundled with the app (to send them to the keychain) */
export async function readAssetBytes(module: number): Promise<Uint8Array> {
  const asset = Asset.fromModule(module);
  await asset.downloadAsync(); // in development the file comes from Metro; in a release build it is inside the APK
  if (!asset.localUri) throw new Error('Tema dosyası okunamadı.');
  return new File(asset.localUri).bytes();
}
