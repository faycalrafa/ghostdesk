import assert from 'node:assert/strict';
import test from 'node:test';

import { correction, stateBody, textsFor, timeText } from '../web/cast/cast.js';

test('a receiver jumps, speeds up or slows down by how far off it is', () => {
  assert.deepEqual(correction(1501), { jump: true, rate: 1 });
  assert.deepEqual(correction(-2000), { jump: true, rate: 1 });
  assert.deepEqual(correction(1500), { jump: false, rate: 1.05 });
  assert.deepEqual(correction(-301), { jump: false, rate: 0.95 });
  assert.deepEqual(correction(300), { jump: false, rate: 1 });
  // Once begun it goes on until it is right.
  assert.deepEqual(correction(200, 1.05), { jump: false, rate: 1.05 });
  assert.deepEqual(correction(40, 1.05), { jump: false, rate: 1 });
  assert.deepEqual(correction(-200, 0.95), { jump: false, rate: 0.95 });
  assert.deepEqual(correction(100, 0.95), { jump: false, rate: 1 });
});

test('times and languages', () => {
  assert.equal(timeText(65_000), '1:05');
  assert.equal(timeText(3_600_000), '1:00:00');
  assert.equal(textsFor('fr-CH').play, 'Lire');
  assert.equal(textsFor('zh-TW').play, '播放');
  assert.equal(textsFor('nl').tap, 'Tap to play');
  for (const tag of ['en', 'de', 'es', 'fr', 'ja', 'ko', 'pt', 'zh-CN', 'zh-HK']) {
    assert.ok(Object.values(textsFor(tag)).every(Boolean), tag);
  }
});

test('the state a page sends', () => {
  assert.deepEqual(stateBody('playing', 1200, 60000, true), { t: 'state', at: 'playing', pos: 1200, dur: 60000, hidden: true });
});
