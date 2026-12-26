import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { SUPPORTED_LOCALES } from '../web/i18n.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const I18N_PACKS_DIR = path.resolve(__dirname, '../web/i18n');

test('all 8 external locale JSON packs exist and contain valid non-empty string entries', () => {
  const externalLocales = SUPPORTED_LOCALES.filter((lang) => lang !== 'en');
  assert.equal(externalLocales.length, 8);

  const files = fs.readdirSync(I18N_PACKS_DIR).filter((f) => f.endsWith('.json')).sort();
  assert.deepEqual(
    files,
    externalLocales.map((lang) => `${lang}.json`).sort(),
  );

  for (const lang of externalLocales) {
    const packPath = path.join(I18N_PACKS_DIR, `${lang}.json`);
    const pack = JSON.parse(fs.readFileSync(packPath, 'utf8'));
    assert.ok(pack && typeof pack === 'object' && !Array.isArray(pack), `${lang}.json must be a JSON object`);

    const entries = Object.entries(pack);
    assert.ok(entries.length > 0, `${lang}.json must not be empty`);
    for (const [key, value] of entries) {
      assert.equal(typeof value, 'string', `${lang}.json key ${key} must map to a string`);
      assert.ok(value.trim().length > 0, `${lang}.json key ${key} must be non-empty`);
    }
    assert.ok(typeof pack['conn.connect'] === 'string' && pack['conn.connect'] !== 'conn.connect');
    assert.ok(typeof pack['stage.aria'] === 'string' && pack['stage.aria'] !== 'stage.aria');
  }
});

const readPack = (lang) => Object.assign({}, ...['', 'hub']
  .map((folder) => JSON.parse(fs.readFileSync(path.join(I18N_PACKS_DIR, folder, `${lang}.json`), 'utf8'))));

test('every English key exists in all eight locale packs, and no pack has extra keys', () => {
  const source = fs.readFileSync(path.resolve(__dirname, '../web/i18n.js'), 'utf8');
  const dict = source.slice(source.indexOf('const EN_DICT'), source.indexOf('\n};', source.indexOf('const EN_DICT')));
  const keys = [...dict.matchAll(/^\s*["']([\w.-]+)["']:/gm)].map((m) => m[1]).sort();
  assert.ok(keys.includes('stage.aria') && keys.includes('gp.copyFailed'));
  for (const lang of SUPPORTED_LOCALES.filter((l) => l !== 'en')) {
    assert.deepEqual(Object.keys(readPack(lang)).sort(), keys, `${lang}.json`);
  }
});

test('language packs load from the host that serves the viewer', async () => {
  const { setLocale, t } = await import('../web/i18n.js');
  const realFetch = globalThis.fetch;
  const urls = [];
  globalThis.fetch = async (url) => {
    urls.push(String(url));
    const lang = String(url).match(/\/([\w-]+)\.json/)[1];
    const folder = String(url).includes('/hub/') ? 'hub' : '';
    return { ok: true, json: async () => JSON.parse(fs.readFileSync(path.join(I18N_PACKS_DIR, folder, `${lang}.json`), 'utf8')) };
  };
  try {
    await setLocale('fr');
    assert.match(urls[0], /^\/i18n\/fr\.json\?v=[0-9a-f]+$/);
    assert.equal(t('toolbar.sendFile'), 'Envoyer un fichier');
  } finally {
    globalThis.fetch = realFetch;
    await setLocale('en');
  }
});
