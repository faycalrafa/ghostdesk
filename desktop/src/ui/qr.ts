// Reads a QR code from a picture, and the name in a code that finds a person (R13).

import jsQR from 'jsqr';

const PICTURE_MAX = 20 * 1024 * 1024;

export interface Pixels { data: Uint8ClampedArray; width: number; height: number }
/** The picture with a longest side of at most `side`; a smaller one keeps its size. */
export type Draw = (blob: Blob, side: number) => Promise<Pixels>;

const drawn: Draw = async (blob, side) => {
  const picture = await createImageBitmap(blob);
  try {
    const scale = Math.min(1, side / Math.max(picture.width, picture.height));
    const width = Math.max(1, Math.round(picture.width * scale));
    const height = Math.max(1, Math.round(picture.height * scale));
    const context = new OffscreenCanvas(width, height).getContext('2d')!;
    context.drawImage(picture, 0, 0, width, height);
    return context.getImageData(0, 0, width, height);
  } finally {
    picture.close();
  }
};

/** The text of the QR code in a picture, dark on light or light on dark; null when there is none. */
export async function readQr(blob: Blob, draw: Draw = drawn): Promise<string | null> {
  if (blob.size > PICTURE_MAX) return null;
  try {
    for (const side of [1600, 800]) {
      const { data, width, height } = await draw(blob, side);
      const found = jsQR(data, width, height, { inversionAttempts: 'attemptBoth' });
      if (found?.data) return found.data;
    }
  } catch {} // not a picture
  return null;
}

/** The name, else the username, that a `lightsout://me/` text carries; "" when it cannot be told. */
export function codeName(code: string): string {
  try {
    const body = code.replace(/\s/g, '').slice('lightsout://me/'.length).replace(/-/g, '+').replace(/_/g, '/');
    const bytes = Uint8Array.from(atob(body), (c) => c.charCodeAt(0));
    const read = (at: number) => new TextDecoder().decode(bytes.subarray(at + 1, at + 1 + bytes[at]!));
    const user = 21; // version, id, made at
    return read(user + 1 + bytes[user]!) || read(user);
  } catch {
    return '';
  }
}
