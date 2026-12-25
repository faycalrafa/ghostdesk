import test from 'node:test';
import assert from 'node:assert/strict';
import { deviceActions, shownName, sortDevices } from '../web/hub/hub-model.js';

const device = (id, name, relation, online = true) => ({ id, name, relation, online });

test('devices are online first, then own, friends, others, then by name', () => {
  const list = [
    device('1', 'Zed', 'stranger'), device('2', 'Mine off', 'own', false), device('3', 'Pal', 'friend'),
    device('4', 'B', 'own'), device('5', 'A', 'own'), device('6', 'Away', 'friend', false),
  ];
  assert.deepEqual(sortDevices(list).map((d) => d.id), ['5', '4', '3', '1', '2', '6']);
  assert.equal(list[0].id, '1', 'the given list is not changed');
  assert.deepEqual(sortDevices(undefined), []);
});

test('what can be done depends on the relation', () => {
  assert.deepEqual(deviceActions(device('1', 'a', 'own')), []);
  assert.deepEqual(deviceActions(device('1', 'a', 'friend', false)), ['friend-remote', 'friend-end']);
  assert.deepEqual(deviceActions(device('1', 'a', 'stranger')), ['friend-ask']);
  assert.deepEqual(deviceActions(device('1', 'a', 'stranger', false)), []);
  assert.deepEqual(deviceActions(undefined), []);
});

test('a name loses what hides or reorders text', () => {
  assert.equal(shownName('B\u202Eo\u2028b\u0007'), 'Bob');
  assert.equal(shownName(undefined), '');
});
