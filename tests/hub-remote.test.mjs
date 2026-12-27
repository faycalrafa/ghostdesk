import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import { modifiersOf, sentAsKey, speed } from '../desktop/src/shared/hub/remote-pad.js';
import {
  ACTION, action, base64, button, createRemoteSender, key, move, pad, pointPacket, scroll, text,
} from '../desktop/src/shared/hub/remote-wire.js';
import { encodeConnect, encodeDisconnect, encodeState } from '../web/gamepad-wire.js';

const fixtures = JSON.parse(fs.readFileSync(new URL('./fixtures/remote-packets.json', import.meta.url))).packets;
const bytesOf = (name) => {
  const { kind, hex } = fixtures.find((entry) => entry.name === name);
  return [kind, ...Buffer.from(hex, 'hex')];
};
const is = (packet, name) => assert.deepEqual([...packet], bytesOf(name), name);

test('the packets are the bytes of the fixture', () => {
  is(action(ACTION.ok, true), 'ok down');
  is(action(ACTION.volumeUp, false), 'volume up released');
  is(action(ACTION.home, true), 'home');
  is(move(-3, 400), 'move');
  is(button(2, true), 'right button');
  is(scroll(0, 120), 'scroll one notch down');
  is(text('hé€\u{1F47B}')[0], 'text');
  is(key(true, 2, 'KeyC'), 'ctrl+c');
  is(pad(encodeConnect(1)), 'pad connect');
  is(pad(encodeState(7, { buttons: 1, lx: 100, ly: -100, lt: 255 })), 'pad state');
  is(pad(encodeDisconnect()), 'pad disconnect');
  assert.equal(base64(action(ACTION.ok, true)), 'EAUB');
});

test('the points are the bytes of the shared fixture', () => {
  const points = JSON.parse(fs.readFileSync(new URL('./fixtures/remote-point.json', import.meta.url))).packets;
  assert.equal(points.length, 8);
  for (const { name, kind, hex, result, phase, x, y } of points) {
    if (result === 'ok') assert.deepEqual([...pointPacket(phase, x, y)], [kind, ...Buffer.from(hex, 'hex')], name);
  }
  assert.deepEqual([...pointPacket(0, -5, 70000)], [0x16, 0, 0, 0, 255, 255]);
});

test('long text is cut between characters, and odd codes are left out', () => {
  const packets = text(`a${'€'.repeat(700)}\0`);
  assert.ok(packets.every((p) => p.length <= 1025 && p[0] === 0x14));
  assert.equal(packets.map((p) => new TextDecoder('utf-8', { fatal: true }).decode(p.slice(1))).join(''),
    `a${'€'.repeat(700)}`);
  assert.deepEqual(text(''), []);
  assert.equal(key(true, 0, ''), null);
  assert.equal(key(true, 0, 'x'.repeat(25)), null);
});

function harness() {
  const timers = [];
  const requests = [];
  const sender = createRemoteSender({
    post: (path, body) => new Promise((done, fail) => requests.push({ path, body, done, fail })),
    onError: (error) => requests.push({ error }),
    setTimer: (fn, ms) => timers[timers.push({ fn, ms }) - 1],
    clearTimer: (timer) => timers.splice(timers.indexOf(timer), 1),
  });
  const run = (ms) => {
    const at = timers.findIndex((timer) => timer.ms === ms);
    assert.ok(at >= 0, `a ${ms} ms timer`);
    timers.splice(at, 1)[0].fn();
  };
  const settle = () => new Promise((done) => setImmediate(done));
  const packets = (i) => requests[i].body.packets.map((p) => [...Buffer.from(p, 'base64')]);
  return { sender, timers, requests, run, settle, packets };
}

test('packets are collected for 16 ms, moves joined, one request at a time', async () => {
  const h = harness();
  h.sender.push(move(1, 1)); // nothing before a session
  assert.equal(h.timers.length, 0);
  h.sender.start('a');
  h.sender.push(move(1, 2));
  h.sender.push(move(3, 4));
  h.sender.push(scroll(0, 5));
  h.sender.push(scroll(0, 5));
  h.sender.push(button(0, true));
  h.sender.push(move(32000, 0));
  h.sender.push(move(32000, 0));
  h.run(16);
  assert.equal(h.requests[0].path, 'remote/events');
  assert.equal(h.requests[0].body.id, 'a');
  assert.deepEqual(h.packets(0), [move(4, 6), scroll(0, 10), button(0, true), move(32000, 0), move(32000, 0)]
    .map((p) => [...p]));
  for (let i = 0; i < 70; i += 1) h.sender.push(button(1, i % 2 === 0));
  assert.equal(h.timers.length, 0, 'no second request while one is on its way');
  h.requests[0].done({});
  await h.settle();
  h.run(16);
  assert.equal(h.packets(1).length, 64);
  h.requests[1].done({});
  await h.settle();
  h.run(16);
  assert.equal(h.packets(2).length, 6);
});

test('what is held is repeated until it is released, and a failure drops what waits', async () => {
  const h = harness();
  h.sender.start('a');
  h.sender.hold('ok', action(ACTION.ok, true), action(ACTION.ok, false));
  h.run(16);
  h.requests[0].done({});
  await h.settle();
  h.run(250);
  h.run(16);
  assert.deepEqual(h.packets(1), [[...action(ACTION.ok, true)]]);
  h.requests[1].done({});
  await h.settle();
  h.sender.releaseAll();
  h.run(16);
  assert.deepEqual(h.packets(2), [[...action(ACTION.ok, false)]]);
  h.sender.push(move(1, 1));
  h.requests[2].fail(new Error('Not connected.'));
  await h.settle();
  assert.equal(h.requests.at(-1).error.message, 'Not connected.');
  assert.equal(h.timers.filter((timer) => timer.ms === 16).length, 0);
  h.sender.stop();
  h.sender.push(move(1, 1));
  assert.equal(h.timers.length, 0);
});

test('the pointer speed and which presses go as keys', () => {
  assert.equal(speed(3), 1);
  assert.equal(speed(14), 1.75);
  assert.equal(speed(100), 2.5);
  const press = (code, extra = {}) => ({ code, key: code, ...extra });
  assert.ok(sentAsKey(press('Backspace')) && sentAsKey(press('Tab')) && sentAsKey(press('KeyC', { ctrlKey: true })));
  assert.ok(!sentAsKey(press('KeyC')) && !sentAsKey(press('ShiftLeft', { shiftKey: true })));
  assert.ok(!sentAsKey(press('KeyQ', { ctrlKey: true, altKey: true, getModifierState: () => true })));
  assert.equal(modifiersOf({ shiftKey: true, ctrlKey: true, altKey: true, metaKey: true }), 15);
});
