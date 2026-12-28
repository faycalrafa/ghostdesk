import test from 'node:test';
import assert from 'node:assert/strict';
import { deviceActions, shownName, sortDevices } from '../desktop/src/shared/hub/hub-model.js';
import { bluetoothKey, linkBanner, routeKey } from '../desktop/src/shared/hub/link-model.js';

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

test('each way to a device has its name, and an unknown word none', () => {
  for (const route of ['lan', 'tailnet', 'internet', 'router', 'direct', 'bluetooth']) {
    assert.equal(routeKey({ route }), `hub.route.${route}`);
  }
  assert.equal(routeKey({ route: 'node' }), '');
  assert.equal(routeKey({ route: 'pigeon' }), '');
  assert.equal(routeKey({ route: 'toString' }), '');
  assert.equal(routeKey({ route: '' }), '');
  assert.equal(routeKey(undefined), '');
});

test('the direct connection says when it opens and why it failed', () => {
  assert.deepEqual(linkBanner({ state: 'asking', why: '' }), { key: 'hub.link.opening', opening: true });
  assert.deepEqual(linkBanner({ state: 'starting' }), { key: 'hub.link.opening', opening: true });
  for (const why of ['busy', 'denied', 'radio', 'timeout']) {
    assert.deepEqual(linkBanner({ state: 'off', why }), { key: `hub.link.${why}`, opening: false });
  }
  assert.equal(linkBanner({ state: 'off', why: 'ended' }), null);
  assert.equal(linkBanner({ state: 'up' }), null);
  assert.equal(linkBanner(undefined), null);
});

test('Bluetooth says what is missing', () => {
  assert.equal(bluetoothKey({ state: 'off', on: true }), 'hub.bt.off');
  assert.equal(bluetoothKey({ state: 'off', on: false }), '');
  assert.equal(bluetoothKey({ state: 'unavailable', on: true }), 'hub.bt.unavailable');
  assert.equal(bluetoothKey({ state: 'ready', on: true }), '');
});
