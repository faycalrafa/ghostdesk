import test from 'node:test';
import assert from 'node:assert/strict';
import { holdToTalk, radioState, timeLeft } from '../desktop/src/shared/hub/walkie-model.js';

const members = [{ n: 1, callsign: 'Base', you: false }, { n: 2, callsign: 'Me', you: true }];
const walkie = (channel, note = '') => ({
  on: true, callsign: 'Me', note, channels: [],
  channel: channel && { id: 'a', name: 'x', members, floor: 0, talking: false, level: 0, ...channel },
});

test('no walkie-talkie, lobby and joining', () => {
  assert.equal(radioState(undefined).view, 'off');
  assert.equal(radioState({ on: false, channel: null }).view, 'lobby');
  assert.equal(radioState(walkie(null)).view, 'lobby');
  assert.equal(radioState(walkie({ joining: true })).view, 'joining');
});

test('the states of the key', () => {
  assert.equal(radioState(walkie({})).key, 'ready');
  assert.equal(radioState(walkie({}), true).key, 'asking');
  assert.equal(radioState(walkie({ floor: 2, talking: true }), true).key, 'air');
  const heard = radioState(walkie({ floor: 1, level: 250 }));
  assert.deepEqual([heard.key, heard.speaker, heard.level], ['receiving', 'Base', 100]);
  assert.equal(radioState(walkie({ floor: 1 }), true).key, 'busy');
  assert.equal(radioState(walkie({}, 'busy'), true).key, 'busy');
  assert.equal(radioState(walkie({}, 'wait'), true).key, 'wait');
  assert.equal(radioState(walkie({}, 'busy')).key, 'ready');
});

test('a talk has 60 s', () => {
  assert.equal(timeLeft(1000, 1000), 60);
  assert.equal(timeLeft(1000, 13_500), 48);
  assert.equal(timeLeft(0, 90_000), 0);
});

test('press and release reach the host once each, in order', async () => {
  const sent = [];
  let answer;
  const talk = holdToTalk((on) => {
    sent.push(on);
    return on ? new Promise((done) => { answer = done; }) : Promise.resolve();
  });
  talk.press('pointer');
  talk.press('space');
  talk.release('pointer');
  assert.ok(talk.held && talk.has('space'));
  const done = talk.release('space');
  talk.release('space');
  await Promise.resolve();
  assert.deepEqual(sent, [true], 'the release waits for the press');
  answer();
  await done;
  assert.deepEqual(sent, [true, false]);
  assert.equal(talk.held, false);
});

test('releaseAll ends a talk once, and a failed send does not stop the next', async () => {
  const sent = [];
  const talk = holdToTalk(async (on) => {
    sent.push(on);
    throw new Error('refused');
  });
  talk.press('pointer');
  talk.press('click');
  await talk.releaseAll();
  await talk.releaseAll();
  assert.deepEqual(sent, [true, false]);
});
