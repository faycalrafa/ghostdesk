import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {
  createKeyHolder, gamepadAvailability, genericCodes, installGamepad, padState,
} from '../web/gamepad.js';
import { DEFAULT_MAPPING } from '../web/gamepad-model.js';
import { controlLabel } from '../web/gamepad-view.js';
import { SUPPORTED_LOCALES, setLocale } from '../web/i18n.js';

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

test('a mapped Generic stick press sends its key and releases it', () => {
  const log = [];
  const holder = createKeyHolder({ keyHold: (c) => log.push(`+${c}`), keyRelease: (c) => log.push(`-${c}`) });
  const mapping = { ...DEFAULT_MAPPING, l3: 'KeyF' };
  holder.set(genericCodes(snapshot(['l3']), mapping));
  holder.set(genericCodes(snapshot(), mapping));
  assert.deepEqual(log, ['+KeyF', '-KeyF']);
  assert.equal(genericCodes(snapshot(['l3', 'r3']), DEFAULT_MAPPING).size, 0);
});

/* Just enough DOM to install the controller and read its menu. */
function fakeElement() {
  const attrs = {};
  const element = {
    children: [], dataset: {}, className: '', hidden: false, disabled: false, textContent: '',
    setAttribute(name, value) { attrs[name] = String(value); },
    getAttribute: (name) => attrs[name] ?? null,
    append(...nodes) { this.children.push(...nodes); },
    replaceChildren(...nodes) { this.children = nodes; },
    insertAdjacentHTML() {},
    addEventListener() {},
    focus() {},
    querySelector(selector) {
      const action = selector.match(/^\[data-action="(\w+)"\]$/)?.[1];
      return this.children.find((child) => (action
        ? child.getAttribute('data-action') === action
        : child.className.split(' ').includes(selector.slice(1)))) ?? null;
    },
    querySelectorAll: () => [],
  };
  return element;
}

test('Edit layout is disabled while connecting and Back closes the menu', () => {
  const connection = fakeElement();
  globalThis.document = {
    createElement: fakeElement,
    getElementById: (id) => (id === 'connection' ? connection : null),
    addEventListener() {},
  };
  globalThis.window = { addEventListener() {} };
  globalThis.MutationObserver = class { observe() {} };
  const menu = fakeElement();
  menu.hidden = true;
  const button = fakeElement();
  installGamepad({
    bridge: app, button, menu, layer: fakeElement(), input: {},
    getHost: () => ({ platform: 'linux' }), getSession: () => null,
  });
  for (const connecting of [true, false]) {
    connection.hidden = !connecting;
    button.onclick({ stopPropagation() {} });
    assert.equal(menu.querySelector('[data-action="edit"]').disabled, connecting);
    assert.equal(menu.querySelector('.gpEditNote').hidden, !connecting);
    assert.equal(window.__ghostdeskBack(), true);
    assert.equal(menu.hidden, true);
  }
  assert.equal(window.__ghostdeskBack(), false);
  delete globalThis.document;
  delete globalThis.window;
  delete globalThis.MutationObserver;
});

test('Generic mouse controls are named in the current language', async () => {
  const names = () => ['Mouse0', 'Mouse1', 'Mouse2']
    .map((code) => controlLabel('generic', 'south', { south: code })[0]);
  await setLocale('en');
  assert.deepEqual(names(), ['Left click', 'Middle click', 'Right click']);
  const original = globalThis.fetch;
  const pack = JSON.parse(fs.readFileSync(new URL('../web/i18n/fr.json', import.meta.url), 'utf8'));
  globalThis.fetch = async () => ({ ok: true, json: async () => pack });
  await setLocale('fr');
  assert.deepEqual(names(), ['Clic gauche', 'Clic central', 'Clic droit']);
  await setLocale('en');
  globalThis.fetch = original;
});
