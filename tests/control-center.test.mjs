import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import { defaultHideVirtualMouse, pointerModeFrom, pointerStateFor } from '../web/control-center.js';
import { buildUnlockBox, fetchStatus, renderConnectionControls } from '../web/session-controls.js';
import { SUPPORTED_LOCALES, t } from '../web/i18n.js';

const source = fs.readFileSync(new URL('../web/i18n.js', import.meta.url), 'utf8');
const keys = [...source.matchAll(/^\s*"((?:cc|quality)\.[A-Za-z0-9_]+)":/gm)].map((m) => m[1]);

test('every cc. and quality. key exists and is non-empty in all eight locale packs', () => {
  assert.ok(keys.includes('cc.title') && keys.includes('cc.licence'));
  for (const key of ['cc.resolution', 'cc.refresh', 'quality.native', 'quality.auto', 'quality.fps', 'quality.saver']) assert.ok(keys.includes(key), key);
  for (const key of keys) assert.notEqual(t(key), key);
  for (const lang of SUPPORTED_LOCALES.filter((l) => l !== 'en')) {
    const pack = JSON.parse(fs.readFileSync(new URL(`../web/i18n/${lang}.json`, import.meta.url), 'utf8'));
    for (const key of keys) assert.ok(pack[key]?.trim(), `${lang}.json is missing ${key}`);
    assert.ok(pack['quality.fps'].includes('{n}'), lang);
  }
});

test('pointer mode mapping round-trips', () => {
  for (const mode of ['buttons', 'trackpad', 'direct']) {
    for (const hidden of [false, true]) {
      const state = pointerStateFor(mode, hidden);
      assert.equal(pointerModeFrom(state.touch, state.hidden), mode);
    }
  }
  assert.deepEqual(pointerStateFor('direct', true), { touch: 'direct', hidden: true });
});

test('trackpad (hidden virtual mouse) is the default when unset', () => {
  assert.equal(defaultHideVirtualMouse(null), true);
  assert.equal(defaultHideVirtualMouse(undefined), true);
  assert.equal(defaultHideVirtualMouse('0'), false);
  assert.equal(defaultHideVirtualMouse('1'), true);
  assert.equal(pointerModeFrom('mouse', defaultHideVirtualMouse(null)), 'trackpad');
});

function fakeElement(tag) {
  const attrs = {};
  const children = [];
  return {
    tag,
    attrs,
    children,
    value: '',
    setAttribute: (name, value) => { attrs[name] = value; },
    append: (...nodes) => children.push(...nodes),
    blur() {},
    get hidden() { return 'hidden' in attrs; },
    set hidden(on) { if (on) attrs.hidden = ''; else delete attrs.hidden; },
  };
}

const find = (node, test) => (test(node) ? node : node.children?.map((c) => find(c, test)).find(Boolean));

test('an unlock error survives a repaint until a successful unlock, and the password is not kept', async () => {
  const password = 'unlock-test-value';
  let ok = false;
  const sent = [];
  globalThis.document = { createElement: fakeElement, createTextNode: (text) => ({ text }) };
  globalThis.fetch = async (url, init) => {
    sent.push(init.body);
    return { ok, status: ok ? 200 : 401, text: async () => '{}' };
  };
  const error = (box) => find(box, (n) => n.attrs?.role === 'alert');
  const submit = async (box) => {
    const input = find(box, (n) => n.tag === 'input');
    input.value = password;
    const done = find(box, (n) => n.tag === 'form').onsubmit({ preventDefault() {} });
    assert.equal(input.value, '', 'cleared before the request');
    await done;
  };
  try {
    const first = buildUnlockBox();
    assert.equal(error(first).hidden, true);
    await submit(first);
    assert.ok(sent[0].includes(password));
    const repainted = buildUnlockBox();
    assert.equal(error(repainted).hidden, false);
    assert.equal(error(repainted).children[0].text, t('cc.unlockFailed'));
    assert.ok(!JSON.stringify([first, repainted]).includes(password));
    ok = true;
    await submit(repainted);
    assert.equal(error(buildUnlockBox()).hidden, true);
  } finally {
    delete globalThis.document;
    delete globalThis.fetch;
  }
});

test('an unlocked status removes the unlock box, focused or not, and clears the field first', async () => {
  const input = { value: 'unlock-test-value', tagName: 'INPUT', onblur: () => {} };
  let valueAtRemoval = null;
  const box = { querySelector: () => input, remove: () => { valueAtRemoval = input.value; } };
  globalThis.document = { activeElement: input, querySelectorAll: () => [box] };
  const slot = { closest: () => ({ hidden: true }) };
  const status = async (screenLocked) => {
    globalThis.fetch = async () => ({ ok: true, json: async () => ({ screenLocked }) });
    await fetchStatus();
    renderConnectionControls(slot);
  };
  try {
    await status(true);
    assert.equal(valueAtRemoval, null);
    assert.equal(input.value, 'unlock-test-value');
    await status(false);
    assert.equal(valueAtRemoval, '');
    assert.equal(input.onblur, null);
  } finally {
    delete globalThis.document;
    delete globalThis.fetch;
  }
});
