import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import type { AppState, TailscalePeer } from '../src/shared/api.ts';
import { DeviceList } from '../src/ui/devices/DeviceList.tsx';
import { DevicePage, PeerPage } from '../src/ui/devices/DevicePage.tsx';
import { PersonPage } from '../src/ui/devices/PersonPage.tsx';
import { askWords, contactOf, deviceTiles, knownDevices, outcome, peopleGroups, requestQueue, tailscalePeers } from '../src/ui/devices/deviceModel.ts';
import { START, moved } from '../src/ui/nav.ts';
import { Requests } from '../src/ui/requests/Requests.tsx';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const devices = knownDevices(app.hub, app.nearby);
const named = (name: string) => devices.find((device) => device.name === name)!;
const actions = (name: string) => deviceTiles(named(name), app.hub!.services).map((tile) => tile.action);
const size = (bytes: number) => `${bytes} B`;

test('the list has requests, my devices, friends and who else is near', () => {
  const people = peopleGroups(app);
  expect(people.requests.map((request) => request.user)).toEqual(['nouh']);
  expect(people.own.map((d) => d.name)).toEqual(['Pixel 8', 'ThinkPad X1', 'Living room']);
  expect(people.friends.map((friend) => [friend.title, friend.online, friend.unread])).toEqual([['karim', true, 1], ['Samira’s laptop', false, 0]]);
  expect(people.strangers.map((row) => [row.title, row.asked])).toEqual([['Nokia G42', false]]);
});

const nokia = app.hub!.devices.find((device) => device.name === 'Nokia G42')!;
const nouh = (ask: 'sent' | 'none', user = 'nouh') => ({
  ...app,
  hub: { ...app.hub!, asked: [], devices: [nokia, { ...nokia, id: '8'.repeat(32), code: 'QQQQ-2222', name: 'nouh’s laptop' }].map((d) => ({ ...d, person: '7'.repeat(32), ask })) },
  nearby: { ...app.nearby!, devices: [nokia.id, '8'.repeat(32)].map((id) => ({ ...app.nearby!.devices[0]!, id, user, paired: false })) },
}) as AppState;

test('two devices of one person are one row, and a claimed user name stands with a code', () => {
  expect(peopleGroups(nouh('none')).strangers.map((row) => [row.title, row.code, row.devices.length])).toEqual([['nouh', 'Z2XK-9QWE', 2]]);
  const add = renderToStaticMarkup(<DeviceList app={nouh('none')} devices={knownDevices(nouh('none').hub, nouh('none').nearby)} chosen="" />);
  expect(add).toContain('aria-label="Add nouh as a friend"');
  const asked = renderToStaticMarkup(<DeviceList app={nouh('sent')} devices={knownDevices(nouh('sent').hub, nouh('sent').nearby)} chosen="" />);
  expect(asked).toContain('Asked · waits for an answer');
  expect(asked).toContain('aria-label="Take the request back"');
});

test('a request has two named buttons, and a long name stays whole for the ellipsis', () => {
  const long = 'n'.repeat(60);
  const asked = { ...app, hub: { ...app.hub!, asked: [{ ...app.hub!.asked![0]!, user: long }] } };
  const html = renderToStaticMarkup(<DeviceList app={asked} devices={devices} chosen="" />);
  expect(html).toContain(`aria-label="Accept ${long}"`);
  expect(html).toContain(`aria-label="Refuse ${long}"`);
  expect(html).toContain('Wants to be friends');
});

test('a friend’s page has their devices and what counts for all of them', () => {
  const [karim, samira] = app.hub!.friends!;
  const page = renderToStaticMarkup(<PersonPage app={app} person={karim!} devices={devices} />);
  expect(page).toContain('Karim’s Galaxy');
  expect(page).toContain('May control my devices without asking');
  expect(page).not.toContain('Update the app');
  expect(renderToStaticMarkup(<PersonPage app={app} person={samira!} devices={devices} />))
    .toContain('Update the app on Samira’s laptop&#x27;s device.');
});

test('the actions keep the order of the phone app', () => {
  expect(actions('ThinkPad X1')).toEqual(['screen', 'control', 'remote', 'send', 'folders', 'av', 'cast']);
  expect(actions('Pixel 8')).toEqual(['screen', 'remote', 'send', 'folders', 'av', 'cast']);
  expect(actions('Nokia G42')).toEqual(['chat', 'send']);
  const offline = deviceTiles(named('Samira’s laptop'), app.hub!.services).filter((tile) => tile.enabled);
  expect(offline.map((tile) => tile.action)).toEqual(['chat']);
});

test('a device leads to the chat of its person, and one’s own has none', () => {
  const threads = app.hub!.services.chat!.threads;
  const person = [{ ...threads[0]!, id: '9'.repeat(32), devices: [named('Karim’s Galaxy').id] }];
  expect(contactOf(person, named('Karim’s Galaxy').id)).toBe('9'.repeat(32));
  expect(contactOf(person, named('Nokia G42').id)).toBe(named('Nokia G42').id);
  const own = renderToStaticMarkup(<DevicePage app={app} device={named('Pixel 8')} />);
  expect(own).not.toContain('data-action="chat"');
  expect(own).not.toContain('Boarding pass');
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

const peerOf = (over: Partial<TailscalePeer> = {}): TailscalePeer => ({
  id: 'workbox', name: 'Workstation', dns: 'workstation.tail9a2f.ts.net.', os: 'linux',
  url: 'https://workstation.tail9a2f.ts.net:7443', deviceType: 'desktop',
  available: true, canWake: true, viewing: false, latencyMs: 14, networkPath: 'direct', ...over,
});

test('tailscale peers exclude offline and already nearby devices', () => {
  const nearby = {
    ...app.nearby!,
    devices: [{ ...app.nearby!.devices[0]!, tailnetAddress: '100.64.0.9' }],
  };
  const peers: TailscalePeer[] = [
    peerOf(),
    peerOf({ id: 'off', name: 'Offline Box', dns: 'offline.ts.net', available: false }),
    peerOf({ id: 'same-name', name: 'thinkpad x1', dns: 'other.ts.net' }),
    peerOf({ id: 'same-dns', name: 'Other', dns: 'ThinkPad X1.tail.ts.net.' }),
    peerOf({ id: 'same-ip', name: 'IP Box', dns: 'ipbox.ts.net', url: 'https://100.64.0.9:7443' }),
  ];
  expect(tailscalePeers(peers, devices, nearby).map((p) => p.id)).toEqual(['workbox']);
});

test('device list shows tailscale peers and deduplicates asleep entries', () => {
  const tsPeer = peerOf({ id: 'nas', name: 'Attic server', latencyMs: 22, networkPath: 'relay' });
  const withPeer: AppState = { ...app, peers: [tsPeer] };
  const list = renderToStaticMarkup(<DeviceList app={withPeer} devices={devices} chosen="ts:nas" />);
  expect(list).toContain('Tailscale');
  expect(list).toContain('Attic server');
  expect(list).toContain('Relay · 22 ms');
  expect(list).not.toContain('Asleep');
});

test('computer device page has a three-dots menu and phone device page does not', () => {
  const desktopHtml = renderToStaticMarkup(<DevicePage app={app} device={named('ThinkPad X1')} />);
  const phoneHtml = renderToStaticMarkup(<DevicePage app={app} device={named('Pixel 8')} />);
  expect(desktopHtml).toContain('aria-haspopup="menu"');
  expect(phoneHtml).not.toContain('aria-haspopup="menu"');
});

test('peer page renders peer metadata, control button, and three-dots menu', () => {
  const html = renderToStaticMarkup(<PeerPage peer={peerOf()} />);
  expect(html).toContain('Workstation');
  expect(html).toContain('linux · Direct · 14 ms');
  expect(html).toContain('data-action="control"');
  expect(html).toContain('aria-haspopup="menu"');
});

test('a device of somebody else is headed by their user name, and a friend is chosen by key', () => {
  expect(renderToStaticMarkup(<DevicePage app={app} device={named('Karim’s Galaxy')} />)).toContain('karim · Online');
  const there = moved(moved(START, { device: 'x' }), { person: 'p' });
  expect([there.person, there.device, there.opened]).toEqual(['p', '', true]);
  expect(moved(there, { device: 'x' }).person).toBe('');
});
