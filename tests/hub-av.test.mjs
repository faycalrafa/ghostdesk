import test from 'node:test';
import assert from 'node:assert/strict';
import { avChoices, avSession } from '../desktop/src/shared/hub/av-model.js';

const phone = { id: 'p', relation: 'own', type: 'phone', online: true };

test('a phone offers all three, a computer its speakers only', () => {
  assert.deepEqual(avChoices(phone), { modes: ['speaker', 'mic', 'camera'], reason: '' });
  assert.deepEqual(avChoices({ ...phone, relation: 'friend', type: 'computer' }),
    { modes: ['speaker'], reason: 'hub.av.computerOnly' });
});

test('a stranger or an absent device offers nothing, and says why', () => {
  assert.deepEqual(avChoices({ ...phone, relation: 'stranger' }), { modes: [], reason: 'hub.av.pairFirst' });
  assert.deepEqual(avChoices({ ...phone, online: false }), { modes: [], reason: 'hub.av.offline' });
  assert.deepEqual(avChoices(undefined).modes, []);
});

test('what is in use stays shown, so that it can be stopped', () => {
  const sessions = [{ id: 'p', mode: 'mic', state: 'open' }, { id: 'q', mode: 'camera', state: 'open' }];
  assert.deepEqual(avChoices({ ...phone, online: false }, sessions).modes, ['mic']);
});

test('the session of a card', () => {
  const ended = { id: 'p', mode: 'mic', state: 'closed', why: 'declined', channel: 'a' };
  const stopped = { ...ended, why: '', channel: 'b' };
  const live = { ...ended, state: 'opening', why: '', channel: 'c' };
  assert.equal(avSession([ended, live], 'p', 'mic'), live);
  assert.equal(avSession([stopped, ended], 'p', 'mic'), ended);
  assert.equal(avSession([stopped, ended], 'p', 'mic', new Set(['a'])), null);
  assert.equal(avSession(undefined, 'p', 'mic'), null);
});
