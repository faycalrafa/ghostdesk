import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { castChoices, castState, castWhyKey, timeText } from '../desktop/src/shared/hub/cast-model.js';

test('a host that says nothing gives safe defaults', () => {
  assert.deepEqual(castState(undefined), {
    phase: 'idle', title: '', playing: false, pos: 0, dur: 0, live: false, receivers: [], here: [],
  });
  assert.deepEqual(castState({ playing_here: [{ channel: 'a' }] }).here, [{ channel: 'a' }]);
});

test('times read as minutes, then hours', () => {
  assert.equal(timeText(0), '0:00');
  assert.equal(timeText(65000), '1:05');
  assert.equal(timeText(3723000), '1:02:03');
});

test('strangers and devices that are away are not offered', () => {
  const devices = [
    { id: '1', relation: 'own', online: true },
    { id: '2', relation: 'stranger', online: true },
    { id: '3', relation: 'friend', online: false },
    { id: '4', relation: 'friend', online: true },
  ];
  assert.deepEqual(castChoices(devices).map((d) => d.id), ['1', '4']);
});

test('every reason has a sentence', () => {
  const words = ['drm', 'format', 'off', 'full', 'slow', 'unpaired', 'permission', 'unavailable', 'invalid',
    'connection', 'refused', 'left'];
  const source = readFileSync(new URL('../web/i18n.js', import.meta.url), 'utf8');
  for (const word of words) assert.ok(source.includes(`"${castWhyKey(word)}":`), word);
  assert.equal(castWhyKey('other'), '');
});
