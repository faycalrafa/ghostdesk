// Which code the app runs: its own, or the newer one that came with an update of the host.

import { join } from 'node:path';

export type Picked = { dir: string; version: string } | { stale: true } | null;

const VERSION = /^\d+\.\d+\.\d+$/;

function isHigher(a: string, b: string): boolean {
  const [x, y] = [a, b].map((value) => value.split('.').map(Number)) as [number[], number[]];
  const i = x.findIndex((part, index) => part !== y[index]);
  return i >= 0 && x[i]! > (y[i] ?? 0);
}

/** `read` gives the text of a file, or null; `base` is the folder of the host's updates. */
export function pickApp(own: { version: string; electron: number }, read: (path: string) => string | null, base: string): Picked {
  const dir = join(base, 'current/desktop');
  let version: unknown;
  let electron: unknown;
  try {
    ({ version, electronMajor: electron } = JSON.parse(read(join(dir, 'package.json')) ?? '') as Record<string, unknown>);
  } catch {
    return null;
  }
  if (typeof version !== 'string' || !VERSION.test(version) || !isHigher(version, own.version)) return null;
  if (read(join(dir, 'dist/main.cjs')) === null) return null;
  return electron === own.electron ? { dir, version } : { stale: true };
}
