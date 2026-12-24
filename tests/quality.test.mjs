import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {
  QUALITY_IDS,
  loadQuality,
  migrateQuality,
  qualityMaxSize,
  qualityParams,
  saveQuality,
} from '../web/quality.js';

function fakeStorage(initial = {}) {
  const data = new Map(Object.entries(initial));
  globalThis.localStorage = {
    getItem: (key) => data.get(key) ?? null,
    setItem: (key, value) => data.set(key, String(value)),
    removeItem: (key) => data.delete(key),
  };
  return data;
}

test('migration order: stored, saved Data Saver, legacy preset, native', () => {
  const all = { stored: 'game_720p30', legacyPreset: 'game_720p60', savedPrefs: { dataSaver: true } };
  assert.equal(migrateQuality(all), 'game_720p30');
  assert.equal(migrateQuality({ ...all, stored: null }), 'saver');
  assert.equal(migrateQuality({ legacyPreset: 'game_720p60', savedPrefs: { dataSaver: false } }), 'game_720p60');
  assert.equal(migrateQuality({ legacyPreset: 'bogus', savedPrefs: null }), 'native');
  assert.equal(migrateQuality({ stored: 'bogus', legacyPreset: 'saver' }), 'saver');
});

test('load persists the migrated id and drops the legacy key; save rejects unknown ids', () => {
  const data = fakeStorage({ 'ghostdesk.quality': 'bogus', 'ghostdesk.preset': 'game_720p30' });
  assert.equal(loadQuality({}), 'game_720p30');
  assert.deepEqual([...data], [['ghostdesk.quality', 'game_720p30']]);
  saveQuality('bogus');
  assert.equal(data.get('ghostdesk.quality'), 'game_720p30');
  saveQuality('saver');
  assert.equal(loadQuality(), 'saver');
  delete globalThis.localStorage;
  assert.equal(loadQuality({ dataSaver: true }), 'saver');
});

test('params for every id', () => {
  const rows = QUALITY_IDS.map((id) => Object.values(qualityParams(id)));
  assert.deepEqual(rows, [
    [null, null, null, null],
    [60, 7, 1280, 720],
    [30, 4, 1280, 720],
    [30, 2.5, 1280, 720],
  ]);
  assert.deepEqual(qualityParams('bogus'), qualityParams('native'));
});

test('max size: native passthrough, landscape, portrait, capped', () => {
  const native = { maxWidth: 3840, maxHeight: 2160 };
  const landscape = { pixelWidth: 2560, pixelHeight: 1440 };
  assert.equal(qualityMaxSize('native', native, landscape), native);
  assert.equal(qualityMaxSize('native', null, landscape), null);
  assert.deepEqual(qualityMaxSize('saver', native, landscape), { maxWidth: 1280, maxHeight: 720 });
  assert.deepEqual(qualityMaxSize('saver', null, { pixelWidth: 1440, pixelHeight: 2560 }), { maxWidth: 720, maxHeight: 1280 });
  assert.deepEqual(qualityMaxSize('game_720p60', { maxWidth: 800, maxHeight: 600 }, landscape), { maxWidth: 800, maxHeight: 600 });
});

test('a live quality change tells the host which preset paces it', () => {
  const source = fs.readFileSync(new URL('../web/panels.js', import.meta.url), 'utf8');
  const body = source.slice(source.indexOf('function setQuality(id)'), source.indexOf('function openControlCenter'));
  const calls = body.split('updateLiveStream({').length - 1;
  assert.equal(calls, body.split('preset: id,').length - 1);
  assert.equal(calls, 2);
});
