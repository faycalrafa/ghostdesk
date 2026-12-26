import test from 'node:test';
import assert from 'node:assert/strict';
import { createWeakNetworkDetector, nextBuffer } from '../web/stream-health.js';

test('the buffer base follows the ping and never drops to zero on a LAN', () => {
  for (const [rttMs, targetMs] of [[1, 20], [8, 20], [16, 20], [45, 30], [90, 50]]) {
    assert.deepEqual(nextBuffer({ rttMs, droppedDelta: 0 }), { targetMs, extra: 0 });
  }
});

test('dropped frames add room up to a limit, calm probes take it back', () => {
  let state = { extra: 0 };
  for (let i = 0; i < 3; i++) state = nextBuffer({ rttMs: 1, droppedDelta: 5, extra: state.extra });
  assert.equal(state.targetMs, 65);
  for (let i = 0; i < 10; i++) state = nextBuffer({ rttMs: 90, droppedDelta: 5, extra: state.extra });
  assert.equal(state.targetMs, 95);
  assert.equal(nextBuffer({ rttMs: 1, droppedDelta: 1, extra: 45 }).extra, 45);
  assert.equal(nextBuffer({ rttMs: 1, droppedDelta: 0, extra: 45 }).extra, 40);
});

test('no ping changes nothing', () => {
  assert.deepEqual(nextBuffer({ rttMs: null, droppedDelta: 5, extra: 15 }), { targetMs: null, extra: 15 });
});

function run(detector, count, sample) {
  let last;
  for (let i = 0; i < count; i++) last = detector.sample(sample);
  return last;
}

test('loss is a network problem', () => {
  const check = run(createWeakNetworkDetector(), 9, { pktsDelta: 100, lossPct: 6 });
  assert.equal(check.trigger, true);
  assert.equal(check.cause, 'network');
});

test('dropped frames without loss are the device', () => {
  const check = run(createWeakNetworkDetector(), 9, { pktsDelta: 100, framesDroppedDelta: 6 });
  assert.equal(check.trigger, true);
  assert.equal(check.cause, 'device');
});

test('a change of cause starts the streak anew', () => {
  const detector = createWeakNetworkDetector();
  run(detector, 8, { pktsDelta: 100, framesDroppedDelta: 6 });
  const check = detector.sample({ pktsDelta: 100, lossPct: 6 });
  assert.equal(check.trigger, false);
  assert.equal(check.streak, 1);
});
