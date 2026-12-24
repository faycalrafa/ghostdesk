import test from 'node:test';
import assert from 'node:assert/strict';
import { createPhysicalPad } from '../web/gamepad-physical.js';
import { padState } from '../web/gamepad.js';

function setup() {
  const log = [];
  const at = { active: true, paused: false };
  const pad = createPhysicalPad({
    isActive: () => at.active,
    isPaused: () => at.paused,
    onFirstPress: () => log.push('first'),
    onInput: (snapshot) => log.push(padState(snapshot)),
    onLost: () => log.push('lost'),
  });
  const send = (state = {}) => pad.receive({ connected: true, ...state });
  return { pad, at, send, take: () => log.splice(0) };
}

test('controller state reaches the wire in full range', () => {
  const { send, take } = setup();
  send({ buttons: 0x7fff, lx: -1, ly: 1, rx: 0.5, ry: 0, lt: 0.25, rt: 1 });
  assert.deepEqual(take(), [{ buttons: 0x7fff, lx: -32767, ly: 32767, rx: 16384, ry: 0, lt: 64, rt: 255 }]);
  send({ buttons: 0x8000, lx: 7, ly: NaN, lt: -3 });
  assert.deepEqual(take(), [{ buttons: 0, lx: 32767, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 }]);
});

test('only a new button press takes over', () => {
  const { at, send, take } = setup();
  at.active = false;
  send({ lx: 1, lt: 1 });
  assert.deepEqual(take(), []);
  send({ buttons: 1 });
  send({ buttons: 1, lx: 0.5 });
  assert.deepEqual(take(), ['first']);
});

test('a control held through an interruption counts again only after it is let go', () => {
  const { pad, send, take } = setup();
  send({ buttons: 1, lx: 1, rt: 1 });
  take();
  pad.interrupt();
  send({ buttons: 3, lx: 0.9, rt: 1 });
  assert.deepEqual(take(), [{ buttons: 2, lx: 0, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 }]);
  send();
  send({ buttons: 1, lx: 1, rt: 1 });
  assert.deepEqual(take().at(-1), { buttons: 1, lx: 32767, ly: 0, rx: 0, ry: 0, lt: 0, rt: 255 });
});

test('nothing is sent while paused, and a press made then stays ignored', () => {
  const { at, send, take } = setup();
  at.paused = true;
  send({ buttons: 1 });
  assert.deepEqual(take(), []);
  at.paused = false;
  send({ buttons: 1, lx: 1 });
  assert.equal(take()[0].buttons, 0);
});

test('a disconnect is reported once and forgets what was held', () => {
  const { pad, send, take } = setup();
  pad.receive({ connected: false });
  assert.deepEqual(take(), []);
  send({ buttons: 1 });
  pad.interrupt();
  pad.receive({ connected: false });
  pad.receive({ connected: false });
  assert.deepEqual(take().slice(1), ['lost']);
  assert.equal(pad.isConnected(), false);
  send({ buttons: 1 });
  assert.equal(take()[0].buttons, 1);
});
