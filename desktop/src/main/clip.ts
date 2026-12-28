// What is in this computer's clipboard, put into that of an own device (contract R12). The page never sees it.

import { randomBytes } from 'node:crypto';
import { chmod, mkdir, rm, writeFile } from 'node:fs/promises';
import { join } from 'node:path';

import { InvalidCall } from './calls.ts';
import type { HostCall } from './calls.ts';

const TEXT_MAX = 256 * 1024;
const PICTURE_MAX = 12 * 1024 * 1024;

export interface ClipPicture { type: 'image/png' | 'image/jpeg'; bytes: Buffer }
export interface ClipDeps {
  picture: () => Promise<ClipPicture | null>;
  text: () => Promise<string>;
  call: (call: HostCall) => Promise<unknown>;
  /** The runtime folder of this user. */
  runtime: string | undefined;
}
export type ClipSent = { send: string } | { why: 'empty' | 'large' };

export async function clipSend(id: unknown, deps: ClipDeps): Promise<ClipSent> {
  if (typeof id !== 'string' || !/^[0-9a-f]{16,32}$/.test(id)) throw new InvalidCall();
  const post = async (body: Record<string, unknown>): Promise<ClipSent> => {
    const answer = await deps.call({ path: '/api/hub/clip/send', method: 'POST', body: { id, ...body } });
    return { send: String((answer as { send?: unknown }).send ?? '') };
  };
  const picture = await deps.picture();
  if (picture?.bytes.length) {
    if (picture.bytes.length > PICTURE_MAX) return { why: 'large' };
    if (!deps.runtime) throw new Error('This could not be sent.');
    const dir = join(deps.runtime, 'ghostdesk-clip');
    await mkdir(dir, { recursive: true, mode: 0o700 });
    await chmod(dir, 0o700);
    const path = join(dir, randomBytes(16).toString('hex'));
    try {
      await writeFile(path, picture.bytes, { mode: 0o600, flag: 'wx' });
      return await post({ type: picture.type, path });
    } finally {
      await rm(path, { force: true }); // the host has read it once it answered
    }
  }
  const text = Buffer.from(await deps.text());
  if (!text.length) return { why: 'empty' };
  if (text.length > TEXT_MAX) return { why: 'large' };
  return post({ type: 'text/plain', data: text.toString('base64') });
}
