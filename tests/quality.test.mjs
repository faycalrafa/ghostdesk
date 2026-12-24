import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {
  REFRESH_RATES,
  RESOLUTIONS,
  hostPacing,
  isQuality,
  lastQuality,
  loadQuality,
  makeQuality,
  migrateQuality,
  qualityLabel,
  qualityMaxSize,
  qualityParams,
  saveQuality,
  splitQuality,
} from '../web/quality.js';
import { renderQualityMenus } from '../web/quality-menus.js';

const source = (name) => fs.readFileSync(new URL('../web/' + name, import.meta.url), 'utf8');

function fakeStorage(initial = {}) {
  const data = new Map(Object.entries(initial));
  globalThis.localStorage = {
    getItem: (key) => data.get(key) ?? null,
    setItem: (key, value) => data.set(key, String(value)),
    removeItem: (key) => data.delete(key),
  };
  return data;
}

test('make and split round trip for every pair, unknown parts fall back', () => {
  for (const resolution of RESOLUTIONS) {
    for (const refresh of REFRESH_RATES) {
      const id = makeQuality(resolution, refresh);
      assert.ok(isQuality(id), id);
      assert.deepEqual(splitQuality(id), { resolution, refresh });
    }
  }
  for (const bad of ['native', 'game_720p60', '720p', '720p-90', '720p-60-x', '4k-60', '', null, undefined, 7]) {
    assert.equal(isQuality(bad), false, String(bad));
  }
  assert.equal(makeQuality('4k', '60'), 'native-auto');
  assert.deepEqual(splitQuality('bogus'), { resolution: 'native', refresh: 'auto' });
  assert.deepEqual(splitQuality('saver'), { resolution: '720p', refresh: '30' });
});

test('every old value migrates', () => {
  const values = [['native', 'native-auto'], ['game_720p60', '720p-60'], ['game_720p30', '720p-30'], ['saver', 'saver'], ['bogus', 'native-auto'], ['constructor', 'native-auto']];
  for (const [old, id] of values) {
    assert.equal(migrateQuality({ stored: old }), id);
    assert.equal(migrateQuality({ legacyPreset: old }), id);
    assert.equal(migrateQuality({ savedPrefs: { quality: old } }), id);
  }
  assert.equal(migrateQuality({ stored: '1080p-60' }), '1080p-60');
  assert.equal(migrateQuality(), 'native-auto');
});

test('migration order: stored, saved per-display values, legacy preset, native', () => {
  const all = { stored: 'game_720p30', legacyPreset: 'game_720p60', savedPrefs: { dataSaver: true } };
  assert.equal(migrateQuality(all), '720p-30');
  assert.equal(migrateQuality({ ...all, stored: null }), 'saver');
  assert.equal(migrateQuality({ legacyPreset: 'game_720p60', savedPrefs: { dataSaver: false } }), '720p-60');
  assert.equal(migrateQuality({ stored: 'bogus', legacyPreset: 'saver' }), 'saver');
});

test('load persists the migrated id and drops the legacy key; save rejects unknown ids', () => {
  const data = fakeStorage({ 'ghostdesk.quality': 'bogus', 'ghostdesk.preset': 'game_720p60' });
  assert.equal(loadQuality({}), '720p-60');
  assert.deepEqual([...data], [['ghostdesk.quality', '720p-60'], ['ghostdesk.quality.last', '720p-60']]);
  saveQuality('bogus');
  assert.equal(data.get('ghostdesk.quality'), '720p-60');
  delete globalThis.localStorage;
  assert.equal(loadQuality({ dataSaver: true }), 'saver');
  assert.equal(lastQuality(), '720p-30');
});

test('Data Saver remembers the choice it replaced', () => {
  fakeStorage({ 'ghostdesk.quality': 'saver' });
  assert.equal(loadQuality(), 'saver');
  assert.equal(lastQuality(), '720p-30');
  saveQuality('1080p-auto');
  saveQuality('saver');
  assert.equal(loadQuality(), 'saver');
  assert.equal(lastQuality(), '1080p-auto');
  delete globalThis.localStorage;
});

test('params for every id', () => {
  const table = {
    '360p': [640, 360, 1.5, 2.5, 3.5],
    '480p': [854, 480, 2.5, 4, 5.6],
    '720p': [1280, 720, 4, 7, 9.8],
    '1080p': [1920, 1080, 8, 14, 19.6],
    native: [null, null, null, null, null],
  };
  assert.deepEqual(Object.keys(table), RESOLUTIONS);
  for (const [resolution, [maxLong, maxShort, at30, at60, above60]] of Object.entries(table)) {
    const params = (fps, maxBitrateMbps) => ({ fps, maxBitrateMbps, maxLong, maxShort });
    assert.deepEqual(qualityParams(resolution + '-30', 120), params(30, at30));
    assert.deepEqual(qualityParams(resolution + '-60', 120), params(60, at60));
    assert.deepEqual(qualityParams(resolution + '-auto'), params(null, at60));
    assert.deepEqual(qualityParams(resolution + '-auto', 60), params(null, at60));
    assert.deepEqual(qualityParams(resolution + '-auto', 90), params(null, above60));
    assert.deepEqual(qualityParams(resolution + '-auto', 120), params(null, above60));
  }
  assert.deepEqual(qualityParams('saver', 120), { fps: 30, maxBitrateMbps: 2.5, maxLong: 1280, maxShort: 720 });
  assert.deepEqual(qualityParams('bogus'), qualityParams('native-auto'));
});

test('max size: native passthrough, landscape, portrait, small displays', () => {
  const native = { maxWidth: 3840, maxHeight: 2160 };
  const landscape = { pixelWidth: 2560, pixelHeight: 1440 };
  const portrait = { pixelWidth: 1440, pixelHeight: 2560 };
  for (const refresh of REFRESH_RATES) {
    assert.equal(qualityMaxSize('native-' + refresh, native, landscape), native);
    assert.equal(qualityMaxSize('native-' + refresh, null, landscape), null);
    for (const [resolution, long, short] of [['360p', 640, 360], ['480p', 854, 480], ['720p', 1280, 720], ['1080p', 1920, 1080]]) {
      const id = `${resolution}-${refresh}`;
      assert.deepEqual(qualityMaxSize(id, native, landscape), { maxWidth: long, maxHeight: short });
      assert.deepEqual(qualityMaxSize(id, null, portrait), { maxWidth: short, maxHeight: long });
    }
  }
  assert.deepEqual(qualityMaxSize('saver', null, portrait), { maxWidth: 720, maxHeight: 1280 });
  assert.deepEqual(qualityMaxSize('1080p-60', { maxWidth: 800, maxHeight: 600 }, landscape), { maxWidth: 800, maxHeight: 600 });
});

test('host pacing: a fixed rate is steady at every resolution, Auto and Data Saver are not', () => {
  for (const resolution of RESOLUTIONS) {
    assert.deepEqual(hostPacing(resolution + '-30'), { preset: 'native', steady: true });
    assert.deepEqual(hostPacing(resolution + '-60'), { preset: 'native', steady: true });
    assert.deepEqual(hostPacing(resolution + '-auto'), { preset: 'native', steady: false });
  }
  assert.deepEqual(hostPacing('saver'), { preset: 'saver', steady: false });
});

test('the offer and both live updates send the pacing', () => {
  const panels = source('panels.js');
  const body = panels.slice(panels.indexOf('function setQuality(id)'), panels.indexOf('function openControlCenter'));
  assert.equal(body.split('updateLiveStream({').length - 1, 2);
  assert.equal(body.split('...hostPacing(id),').length - 1, 2);
  const session = source('session.js');
  assert.ok(session.indexOf('Object.assign(request, hostPacing(prefs.quality))') < session.indexOf("api('/api/offer', 'POST', request)"));
  assert.ok(session.includes('Object.assign(request, hostPacing(prefs.quality))'));
});

test('labels', () => {
  assert.equal(qualityLabel('720p-60'), '720p · 60 fps');
  assert.equal(qualityLabel('native-auto'), 'Native · Auto (max)');
  assert.equal(qualityLabel('saver'), 'Data Saver');
});

function fakeH(tag, attrs = {}, ...children) {
  const node = { tag, attrs, children, disabled: false, value: '', textContent: '' };
  node.append = (...more) => children.push(...more);
  node.setAttribute = (name, value) => { attrs[name] = value; };
  Object.defineProperty(node, 'lastChild', { get: () => children.at(-1) });
  return node;
}

test('one menu never resets the other, and Data Saver returns to the last choice', () => {
  fakeStorage();
  const chosen = [];
  let toggle;
  const switchRow = (label, checked, onToggle) => {
    toggle = onToggle;
    return fakeH('div', {}, label, fakeH('button', { 'aria-checked': String(checked) }));
  };
  const menus = renderQualityMenus({
    value: '480p-60',
    onChange: (id) => { chosen.push(id); saveQuality(id); },
    h: fakeH,
    switchRow,
    getFps: () => 120,
  });
  const [grid, description, saver] = menus.nodes;
  const [resolution, refresh] = grid.children.map((field) => field.children[1]);
  assert.deepEqual(resolution.children.map((o) => o.children[0]), ['360p', '480p', '720p', '1080p', 'Native']);
  assert.deepEqual(refresh.children.map((o) => o.children[0]), ['30 fps', '60 fps', 'Auto (max)']);
  resolution.value = '1080p';
  resolution.attrs.onchange();
  refresh.value = 'auto';
  refresh.attrs.onchange();
  assert.equal(description.textContent, '1920 × 1080 · 120 fps · 19.6 Mbps');
  resolution.value = 'native';
  resolution.attrs.onchange();
  assert.equal(description.textContent, 'Full desktop resolution');
  toggle(true);
  assert.deepEqual([resolution.value, refresh.value, resolution.disabled, refresh.disabled], ['720p', '30', true, true]);
  assert.equal(description.textContent, '1280 × 720 · 30 fps · 2.5 Mbps');
  assert.equal(saver.lastChild.attrs['aria-checked'], 'true');
  toggle(false);
  assert.deepEqual([resolution.value, refresh.value, resolution.disabled, refresh.disabled], ['native', 'auto', false, false]);
  assert.deepEqual(chosen, ['1080p-60', '1080p-auto', 'native-auto', 'saver', 'native-auto']);
  delete globalThis.localStorage;
});
