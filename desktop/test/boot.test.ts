import { expect, test } from 'bun:test';
import { join } from 'node:path';

import { pickApp } from '../src/main/pick.ts';

const own = { version: '3.2.0', electron: 45 };
const dir = join('/ota', 'current/desktop');

function files(pack: unknown, main: string | null = '//') {
  const all: Record<string, string> = {};
  if (pack !== null) all[join(dir, 'package.json')] = typeof pack === 'string' ? pack : JSON.stringify(pack);
  if (main !== null) all[join(dir, 'dist/main.cjs')] = main;
  return (path: string) => all[path] ?? null;
}
const pick = (pack: unknown, main?: string | null) => pickApp(own, files(pack, main), '/ota');

test('its own without an update', () => {
  expect(pick(null)).toBeNull();
});
test('its own when the update is not newer', () => {
  expect(pick({ version: '3.1.9', electronMajor: 45 })).toBeNull();
  expect(pick({ version: '3.2.0', electronMajor: 45 })).toBeNull();
  expect(pick({ version: '3.1.10', electronMajor: 46 })).toBeNull();
});
test('the newer one, by numbers', () => {
  expect(pick({ version: '3.2.1', electronMajor: 45 })).toEqual({ dir, version: '3.2.1' });
  expect(pick({ version: '3.10.0', electronMajor: 45 })).toEqual({ dir, version: '3.10.0' });
});
test('its own for a damaged file', () => {
  for (const pack of ['{', 'null', '[]', { version: 4 }, { version: '4.0' }, { version: '4.0.0-rc1' }]) {
    expect(pick(pack)).toBeNull();
  }
});
test('stale when the newer one needs another Electron', () => {
  expect(pick({ version: '3.3.0', electronMajor: 46 })).toEqual({ stale: true });
  expect(pick({ version: '3.3.0' })).toEqual({ stale: true });
});
test('its own without main.cjs', () => {
  expect(pick({ version: '3.3.0', electronMajor: 45 }, null)).toBeNull();
});
