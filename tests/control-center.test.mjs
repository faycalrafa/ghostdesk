import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import { pointerModeFrom, pointerStateFor } from '../web/control-center.js';
import { SUPPORTED_LOCALES, t } from '../web/i18n.js';
import { QUALITY_IDS } from '../web/quality.js';

const source = fs.readFileSync(new URL('../web/i18n.js', import.meta.url), 'utf8');
const keys = [...source.matchAll(/^\s*"((?:cc|quality)\.[A-Za-z0-9_]+)":/gm)].map((m) => m[1]);

test('every cc. and quality. key exists and is non-empty in all eight locale packs', () => {
  assert.ok(keys.includes('cc.title') && keys.includes('cc.licence'));
  for (const id of QUALITY_IDS) assert.ok(keys.includes('quality.' + id), id);
  for (const key of keys) assert.notEqual(t(key), key);
  for (const lang of SUPPORTED_LOCALES.filter((l) => l !== 'en')) {
    const pack = JSON.parse(fs.readFileSync(new URL(`../web/i18n/${lang}.json`, import.meta.url), 'utf8'));
    for (const key of keys) assert.ok(pack[key]?.trim(), `${lang}.json is missing ${key}`);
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
