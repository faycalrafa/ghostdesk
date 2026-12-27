// Pictures made small before they are sent, and the files that are dropped, pasted or chosen.

import type { FileInfo } from '../../shared/api.ts';
import { act, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { t } from '../i18n.ts';

export const SIDE = 1600;
export const THUMB_SIDE = 160;
export const PHOTO_MAX = 1_048_576;
export const THUMB_MAX = 12_288;
export const FILES_AT_ONCE = 10;
const QUALITIES = [0.82, 0.7, 0.55, 0.4];
/** A GIF moves and would stand still as a photo, so it goes as a file. */
const AS_PHOTO = ['image/jpeg', 'image/png', 'image/webp', 'image/bmp'];

/** The size with the longest side at most `side`; never larger than it is. */
export function within(w: number, h: number, side: number): { w: number; h: number } {
  const scale = Math.min(1, side / Math.max(w, h, 1));
  return { w: Math.max(1, Math.round(w * scale)), h: Math.max(1, Math.round(h * scale)) };
}

async function jpeg(picture: ImageBitmap, side: number, quality: number): Promise<{ bytes: Uint8Array; w: number; h: number }> {
  const size = within(picture.width, picture.height, side);
  const canvas = document.createElement('canvas');
  canvas.width = size.w;
  canvas.height = size.h;
  const paint = canvas.getContext('2d')!;
  paint.fillStyle = 'white'; // what was clear would turn black
  paint.fillRect(0, 0, size.w, size.h);
  paint.drawImage(picture, 0, 0, size.w, size.h);
  const blob = await new Promise<Blob | null>((done) => { canvas.toBlob(done, 'image/jpeg', quality); });
  if (!blob) throw new Error('no picture');
  return { bytes: new Uint8Array(await blob.arrayBuffer()), ...size };
}

/** The small picture that travels with the message; "" when even that is too large. */
async function thumbOf(picture: ImageBitmap): Promise<string> {
  const { bytes } = await jpeg(picture, THUMB_SIDE, 0.5);
  return bytes.length <= THUMB_MAX ? btoa(String.fromCharCode(...bytes)) : '';
}

/** Size and small picture of a file that goes as it is; nothing when it is no picture. */
async function look(file: File): Promise<Omit<FileInfo, 'photo'>> {
  if (!file.type.startsWith('image/')) return {};
  const picture = await createImageBitmap(file).catch(() => null);
  if (!picture) return {};
  try {
    const thumb = await thumbOf(picture);
    return { w: picture.width, h: picture.height, ...(thumb ? { thumb } : {}) };
  } catch {
    return {};
  } finally {
    picture.close();
  }
}

async function prepare(file: File) {
  const picture = await createImageBitmap(file);
  try {
    let photo = await jpeg(picture, SIDE, QUALITIES[0]!);
    for (const quality of QUALITIES.slice(1)) {
      if (photo.bytes.length <= PHOTO_MAX) break;
      photo = await jpeg(picture, SIDE, quality);
    }
    if (photo.bytes.length > PHOTO_MAX) return null;
    return { bytes: photo.bytes, info: { w: photo.w, h: photo.h, thumb: await thumbOf(picture) } };
  } finally {
    picture.close();
  }
}

async function sendAsFile(contact: string, file: File) {
  const path = bridge().pathOf(file);
  if (path) await act('chatFile', contact, path, '', { photo: false, ...await look(file) });
  else say(t('hub.failed'), true);
}

/**
 * Pictures go as photos, everything else as the file it is; with `asFile` pictures too. One after the other, so that
 * their order stays.
 */
export async function sendFiles(contact: string, files: File[], asFile = false) {
  if (files.length > FILES_AT_ONCE) say(t('desk.tooMany'));
  for (const file of files.slice(0, FILES_AT_ONCE)) {
    const photo = !asFile && AS_PHOTO.includes(file.type) ? await prepare(file).catch(() => null) : null;
    if (photo) {
      try {
        await bridge().sendPhoto(contact, photo.bytes, photo.info);
      } catch (error) {
        say((error instanceof Error && error.message) || t('hub.failed'), true);
      }
      continue;
    }
    await sendAsFile(contact, file);
  }
}
