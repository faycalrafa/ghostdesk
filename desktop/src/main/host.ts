// Requests to GhostDesk on this computer. This file alone reads the local key: it is read for each
// request, goes to 127.0.0.1 only, and is never logged, put in an error or handed on.

import { mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { request } from 'node:http';
import { homedir } from 'node:os';
import { dirname, isAbsolute, join } from 'node:path';

import type { PhotoInfo } from '../shared/api.ts';
import { InvalidCall, buildCall } from './calls.ts';
import type { HostCall } from './calls.ts';

export const DEFAULT_PORT = 7442;
const TIMEOUT_MS = 10_000;
const JSON_MAX = 8 * 1024 * 1024;
export const PICTURE_MAX = 32 * 1024 * 1024;
/** Of a picture in a chat, both ways: what the host keeps as small media. */
export const MEDIA_MAX = 1024 * 1024;
/** Of a picture of a person (contract R14). */
export const FACE_MAX = 49_152;
const KEY = /^[0-9a-f]{64}$/;
const PNG = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

/** `status` 0 when nothing answered. The message is a sentence for the user, or empty. */
export class HostError extends Error {
  readonly status: number;
  constructor(status: number, message = '') {
    super(message);
    this.status = status;
  }
}

/** Where `tr_settings_local_key_path` of the host puts the key. */
export function keyPath(env: NodeJS.ProcessEnv = process.env): string {
  const settings = env.GHOSTDESK_SETTINGS_PATH;
  if (settings) return settings.lastIndexOf('/') > 0 ? join(dirname(settings), 'local.key') : 'local.key';
  const config = env.XDG_CONFIG_HOME && isAbsolute(env.XDG_CONFIG_HOME) ? env.XDG_CONFIG_HOME : join(homedir(), '.config');
  return join(config, 'ghostdesk', 'local.key');
}

export function hostPort(env: NodeJS.ProcessEnv = process.env): number {
  const port = Number(env.GHOSTDESK_DESKTOP_PORT);
  return Number.isInteger(port) && port > 0 && port < 65536 ? port : DEFAULT_PORT;
}

async function readKey(): Promise<string> {
  const key = (await readFile(keyPath(), 'utf8').catch(() => '')).trim();
  if (!KEY.test(key)) throw new HostError(0);
  return key;
}

interface Raw { status: number; type: string; body: Buffer }

function send(call: HostCall, port: number, key: string, max: number, signal?: AbortSignal): Promise<Raw> {
  const authority = `127.0.0.1:${port}`;
  const body = call.body === undefined ? undefined : Buffer.from(JSON.stringify(call.body));
  return new Promise((resolve, reject) => {
    const fail = () => {
      clearTimeout(timer);
      reject(new HostError(0));
    };
    const req = request({
      host: '127.0.0.1', port, path: call.path, method: call.method, agent: false,
      ...(signal ? { signal } : {}),
      headers: {
        Host: authority,
        Origin: `http://${authority}`,
        'X-GhostDesk-Local': key,
        ...(body ? { 'Content-Type': 'application/json', 'Content-Length': body.length } : {}),
      },
    }, (res) => {
      const parts: Buffer[] = [];
      let size = 0;
      res.on('data', (part: Buffer) => {
        size += part.length;
        if (size <= max) {
          parts.push(part);
          return;
        }
        fail(); // before the end: what came so far must not pass as the whole
        req.destroy();
      });
      res.on('error', fail);
      res.on('close', () => (res.complete ? undefined : fail()));
      res.on('end', () => {
        clearTimeout(timer);
        resolve({ status: res.statusCode ?? 0, type: String(res.headers['content-type'] ?? ''), body: Buffer.concat(parts) });
      });
    });
    const timer = setTimeout(() => req.destroy(), call.timeoutMs ?? TIMEOUT_MS);
    req.on('error', fail); // what Node says about it could name the request
    req.end(body, () => body?.fill(0)); // it may hold a passkey
  });
}

function failure(raw: Raw, key: string): HostError {
  let said = '';
  try {
    const answer: unknown = JSON.parse(raw.body.toString('utf8'));
    const error = (answer as { error?: unknown } | null)?.error;
    if (typeof error === 'string') said = error.slice(0, 400);
  } catch {}
  return new HostError(raw.status, said.includes(key) ? '' : said);
}

export async function callHost(call: HostCall, options: { port?: number; signal?: AbortSignal } = {}): Promise<unknown> {
  const key = await readKey();
  const raw = await send(call, options.port ?? hostPort(), key, JSON_MAX, options.signal);
  if (raw.status !== 200) throw failure(raw, key);
  try {
    return JSON.parse(raw.body.toString('utf8') || '{}');
  } catch {
    throw new HostError(raw.status);
  }
}

/** The bytes of a finished picture; anything but a PNG is refused. */
export async function fetchPicture(call: HostCall, options: { port?: number } = {}): Promise<Buffer> {
  const key = await readKey();
  const raw = await send(call, options.port ?? hostPort(), key, PICTURE_MAX);
  if (raw.status !== 200) throw failure(raw, key);
  if (!raw.type.startsWith('image/png') || !raw.body.subarray(0, PNG.length).equals(PNG)) throw new HostError(raw.status);
  return raw.body;
}

function isImage(bytes: Buffer): boolean {
  const starts = (at: number, text: string) => bytes.toString('latin1', at, at + text.length) === text;
  return starts(0, '\xff\xd8\xff') || starts(0, '\x89PNG\r\n\x1a\n') || (starts(0, 'RIFF') && starts(8, 'WEBP'))
    || starts(0, 'GIF87a') || starts(0, 'GIF89a');
}

/** The bytes of a picture in a chat; anything but JPEG, PNG, WebP or GIF of at most 1 MiB is refused. */
export async function fetchMedia(call: HostCall, options: { port?: number } = {}): Promise<Buffer> {
  const key = await readKey();
  const raw = await send(call, options.port ?? hostPort(), key, MEDIA_MAX);
  if (raw.status !== 200) throw failure(raw, key);
  if (!isImage(raw.body)) throw new HostError(raw.status);
  return raw.body;
}

/** The picture of a person; anything but a JPEG of at most 48 KB is refused. */
export async function fetchFace(call: HostCall, options: { port?: number } = {}): Promise<Buffer> {
  const key = await readKey();
  const raw = await send(call, options.port ?? hostPort(), key, FACE_MAX);
  if (raw.status !== 200) throw failure(raw, key);
  if (raw.body[0] !== 0xff || raw.body[1] !== 0xd8 || raw.body[2] !== 0xff) throw new HostError(raw.status);
  return raw.body;
}

/** The host takes a file by its path: the photo is one in a new folder under `temp`, for as long as that takes. */
export async function sendPhoto(
  temp: string, contact: unknown, bytes: unknown, info: unknown, options: { port?: number } = {},
): Promise<void> {
  if (!(bytes instanceof Uint8Array) || bytes.length > MEDIA_MAX || bytes[0] !== 0xff || bytes[1] !== 0xd8 || bytes[2] !== 0xff) {
    throw new InvalidCall();
  }
  const { text = '', w, h, thumb } = (info ?? {}) as PhotoInfo;
  const dir = await mkdtemp(join(temp, 'lightsout-'));
  try {
    const path = join(dir, 'photo.jpg');
    await writeFile(path, bytes, { mode: 0o600 });
    await callHost(buildCall('chatFile', [contact, path, text, { photo: true, w, h, thumb, mime: 'image/jpeg' }]), options);
  } finally {
    await rm(dir, { recursive: true, force: true });
  }
}
