import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import type { AppState } from '../src/shared/api.ts';
import { DeviceList } from '../src/ui/devices/DeviceList.tsx';
import { DevicePage } from '../src/ui/devices/DevicePage.tsx';
import { askWords, deviceGroups, deviceTiles, knownDevices, outcome, requestQueue } from '../src/ui/devices/deviceModel.ts';
import { START, moved } from '../src/ui/nav.ts';
import { Requests } from '../src/ui/requests/Requests.tsx';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const devices = knownDevices(app.hub, app.nearby);
const named = (name: string) => devices.find((device) => device.name === name)!;
const actions = (name: string) => deviceTiles(named(name), app.hub!.services).map((tile) => tile.action);
const size = (bytes: number) => `${bytes} B`;

test('devices stand in three groups, those that are online first', () => {
  expect(deviceGroups(devices).map((group) => [group.key, group.devices.map((d) => d.name)])).toEqual([
    ['own', ['Pixel 8', 'ThinkPad X1', 'Living room']], ['friend', ['Karim’s Galaxy', 'Samira’s laptop']], ['stranger', ['Nokia G42']],
  ]);
});

test('the actions keep the order of the phone app', () => {
  expect(actions('ThinkPad X1')).toEqual(['screen', 'control', 'remote', 'chat', 'send', 'folders', 'av', 'cast']);
  expect(actions('Pixel 8')).toEqual(['screen', 'remote', 'chat', 'send', 'folders', 'av', 'cast']);
  expect(actions('Nokia G42')).toEqual(['chat', 'send']);
  const offline = deviceTiles(named('Samira’s laptop'), app.hub!.services).filter((tile) => tile.enabled);
  expect(offline.map((tile) => tile.action)).toEqual(['chat']);
});

const prompt = { id: '1111111111111111', service: 'friend', name: 'A', relation: 'stranger', user: '', code: 'X', type: 'phone', form: '', args: '{}', device: '' };
const access = { id: '2222222222222222', peerId: '0'.repeat(32), code: 'Y', name: 'B\u202Exe', user: 'Faycal', type: 'desktop', incoming: true, state: 'waiting', reason: '' };
const asking = (prompts: object[], accesses: object[]) => ({
  ...app, hub: { ...app.hub, prompts }, nearby: { ...app.nearby, access: accesses },
}) as unknown as AppState;

test('a new request never takes the place of the open one', () => {
  expect(requestQueue(asking([prompt], [access]), []).map((ask) => ask.id)).toEqual([prompt.id, access.id]);
  expect(requestQueue(asking([prompt], [access]), [access.id]).map((ask) => ask.id)).toEqual([access.id, prompt.id]);
});

test('somebody with my username who is not my device is pointed out', () => {
  const words = askWords({ kind: 'access', id: access.id, access: access as never }, app.nearby, size);
  expect(words.title).toBe('Bxe wants to control this computer');
  expect(words.warning).toContain('not one of your devices');
});

test('a friend who asks for a picture of the screen says so', () => {
  const words = askWords({ kind: 'prompt', id: prompt.id, prompt: { ...prompt, service: 'screen', relation: 'friend' } as never }, app.nearby, size);
  expect(words.title).toBe('A wants a picture of this screen');
});

test('a request takes no click at first, and names come as text', () => {
  const html = renderToStaticMarkup(<Requests app={asking([{ ...prompt, name: '<b>x</b>' }], [])} />);
  expect(html).toContain('&lt;b&gt;x&lt;/b&gt;');
  expect(html).toContain('aria-disabled="true"');
});

test('the list and the page draw what the host says', () => {
  const list = renderToStaticMarkup(<DeviceList app={app} devices={devices} chosen={named('Pixel 8').id} />);
  expect(list).toContain('Sending · 42%');
  expect(list).toContain('Controls this computer');
  const page = renderToStaticMarkup(<DevicePage app={app} device={named('Karim’s Galaxy')} />);
  expect(page).toContain('Let this friend control this computer');
  expect(page).toContain('Remove friend');
});

test('an end has a sentence of its own', () => {
  expect(outcome('transfer', { state: 'done', reason: '', incoming: true })).toBe('Saved in Downloads');
  expect(outcome('access', { state: 'refused', reason: 'declined', incoming: false })).toBe('It was refused');
  expect(outcome('access', { state: 'failed', reason: 'new one', incoming: false })).toBe('The request failed');
});

test('on a narrow window a part starts with its list, and a chosen thing opens', () => {
  const there = moved(START, { device: 'x' });
  expect([there.opened, there.view]).toEqual([true, 'home']);
  expect(moved(there, { tab: 'chats' }).opened).toBe(false);
  expect(moved(there, { tab: 'chats', chat: 'y' }).opened).toBe(true);
  expect(moved({ ...there, view: 'remote' }, { device: 'z' }).view).toBe('home');
});
