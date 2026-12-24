import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import { createKeyHolder, gamepadAvailability, genericCodes, padState } from '../web/gamepad.js';
import { DEFAULT_MAPPING } from '../web/gamepad-model.js';
import { SUPPORTED_LOCALES } from '../web/i18n.js';

const app = { gamepadSupported: () => true };
const snapshot = (held = [], left = { x: 0, y: 0 }, right = { x: 0, y: 0 }) => ({ held: new Set(held), left, right });

test('controller availability follows the app bridge and the host', () => {
  const ready = { platform: 'linux', gamepad: { available: true, reason: '' } };
  const off = { button: false };
  assert.deepEqual(gamepadAvailability({ bridge: undefined, host: ready }), off);
  assert.deepEqual(gamepadAvailability({ bridge: { gamepadSupported: () => false }, host: ready }), off);
  assert.deepEqual(gamepadAvailability({ bridge: app, host: undefined }), off);
  assert.deepEqual(gamepadAvailability({ bridge: app, host: { platform: 'linux' } }), off);
  assert.deepEqual(gamepadAvailability({ bridge: app, host: ready }), { button: true, controllers: true, reason: '' });
  assert.deepEqual(
    gamepadAvailability({ bridge: app, host: { platform: 'linux', gamepad: { available: false, reason: 'permission' } } }),
    { button: true, controllers: false, reason: 'permission' },
  );
  assert.deepEqual(
    gamepadAvailability({ bridge: app, host: { platform: 'windows' } }),
    { button: true, controllers: false, reason: '' },
  );
});

test('a view snapshot becomes wire units', () => {
  assert.deepEqual(
    padState(snapshot(['south', 'l1', 'l2', 'r3', 'dpadRight'], { x: -1, y: 1 }, { x: 0.5, y: 0 })),
    { buttons: 1 | (1 << 4) | (1 << 10) | (1 << 14), lx: -32767, ly: 32767, rx: 16384, ry: 0, lt: 255, rt: 0 },
  );
});

test('two controls mapped to one code release it only when both are up', () => {
  const log = [];
  const holder = createKeyHolder({
    keyHold: (code) => log.push(`+${code}`),
    keyRelease: (code) => log.push(`-${code}`),
    mouseButtonDown: (button) => log.push(`+m${button}`),
    mouseButtonUp: (button) => log.push(`-m${button}`),
  });
  const mapping = { ...DEFAULT_MAPPING, south: 'KeyW' };
  const stickUp = { x: 0, y: -1 };
  holder.set(genericCodes(snapshot(['south'], stickUp), mapping));
  holder.set(genericCodes(snapshot([], stickUp), mapping));
  assert.deepEqual(log, ['+KeyW']);
  holder.set(genericCodes(snapshot(['west', 'east']), mapping));
  holder.release();
  assert.deepEqual(log.slice(1).sort(), ['+m0', '+m2', '-KeyW', '-m0', '-m2']);
});

test('every gp. string exists in every locale', () => {
  const read = (path) => fs.readFileSync(new URL(path, import.meta.url), 'utf8');
  const keys = [...read('../web/i18n.js').matchAll(/^\s*'(gp\.[A-Za-z]+)':/gm)].map((match) => match[1]);
  assert.ok(keys.length >= 40, `only ${keys.length} gp. keys were found`);
  for (const lang of SUPPORTED_LOCALES.filter((name) => name !== 'en')) {
    const pack = JSON.parse(read(`../web/i18n/${lang}.json`));
    for (const key of keys) assert.ok(pack[key]?.trim(), `${lang} is missing ${key}`);
  }
});
