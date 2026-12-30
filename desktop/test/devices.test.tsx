import { expect, test } from 'bun:test';
import { existsSync, mkdtempSync, readFileSync, rmSync, statSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { renderToStaticMarkup } from 'react-dom/server';

import { clipSend } from '../src/main/clip.ts';
import type { AppState, TailscalePeer } from '../src/shared/api.ts';
import { DeviceList } from '../src/ui/devices/DeviceList.tsx';
import { DevicePage, PeerPage } from '../src/ui/devices/DevicePage.tsx';
import { PersonPage } from '../src/ui/devices/PersonPage.tsx';
import { pasteWords, QuickCall, QuickControl, QuickPaste } from '../src/ui/devices/quick.tsx';
import { askWords, contactOf, deviceTiles, friendWay, knownDevices, outcome, ownWays, peopleGroups, requestQueue, stateLine, tailscalePeers } from '../src/ui/devices/deviceModel.ts';
import { START, moved } from '../src/ui/nav.ts';
import { AddPerson, asksAtOnce } from '../src/ui/devices/AddPerson.tsx';
import { codeName, readQr } from '../src/ui/qr.ts';
import type { Draw, Pixels } from '../src/ui/qr.ts';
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
  expect(page).toContain('Let this friend control this computer without asking');
  expect(page).not.toContain('Update the app');
  expect(renderToStaticMarkup(<PersonPage app={app} person={samira!} devices={devices} />))
    .toContain('Update the app on Samira’s laptop&#x27;s device.');
});

test('the actions keep the order of the phone app', () => {
  expect(actions('ThinkPad X1')).toEqual(['screen', 'live', 'control', 'remote', 'send', 'folders', 'av', 'cast']);
  expect(actions('Pixel 8')).toEqual(['screen', 'live', 'control', 'remote', 'send', 'folders', 'av', 'cast']);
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

test('each way is said after the state, and an unknown word not at all', () => {
  const there = (route: string, through = '') => ({ ...named('Pixel 8'), online: true, route, through });
  const words = [['lan', 'Local network'], ['direct', 'Direct Wi-Fi'], ['tailnet', 'Tailscale'], ['internet', 'Internet'], ['router', 'Behind the router'], ['bluetooth', 'Bluetooth']] as const;
  for (const [route, word] of words) expect(stateLine(there(route))).toContain(`Online · ${word}`);
  expect(stateLine(there('node', 'Attic'))).toBe('Online · Through Attic');
  expect(stateLine(there('pigeon'))).toBe('Online');
  expect(stateLine({ ...there('lan'), online: false })).toBe('Offline');
  expect(friendWay([there('bluetooth'), there('node', 'Attic'), there('router')])).toBe('Behind the router');
  expect(friendWay([there('bluetooth'), there('node', 'Attic')])).toBe('Through Attic');
  expect(friendWay([{ ...there('lan'), online: false }])).toBe('');
});

test('the own computer says by which ways it is reached', () => {
  const state = {
    ...app, system: { ...app.system!, addresses: ['192.168.1.42'] }, status: { ...app.status!, url: 'https://x.ts.net' },
    hub: { ...app.hub!, ble: { state: 'ready', on: true }, services: { ...app.hub!.services, net: { ...app.hub!.services.net!, state: 'ready' as const } } },
  };
  expect(ownWays(state)).toEqual(['lan', 'tailnet', 'internet', 'bluetooth']);
  expect(renderToStaticMarkup(<DeviceList app={state} devices={devices} chosen="" />)).toContain('Local network · Tailscale · Internet · Bluetooth');
  expect(ownWays({ ...state, system: { ...state.system, addresses: [] }, status: { ...state.status, url: '' }, hub: { ...state.hub, ble: { state: 'ready', on: false }, services: {} } })).toEqual([]);
});

const calling = { ...app, hub: { ...app.hub!, services: { ...app.hub!.services, call: { state: 'idle' }, live: { state: 'idle' } } } } as unknown as AppState;

/** What a click on a quick button asks the host for. */
async function asked(button: ReturnType<typeof QuickCall>) {
  const calls: unknown[][] = [];
  const before = globalThis.window;
  globalThis.window = { ghostdesk: { call: async (...values: unknown[]) => { calls.push(values); return true; } } } as never;
  try {
    (button!.props as { onClick: () => void }).onClick();
    await Promise.resolve();
  } finally {
    globalThis.window = before;
  }
  return calls;
}
const off = (button: ReturnType<typeof QuickCall>) => (button!.props as { disabled: boolean }).disabled;

test('a row has its own button to control, beside the row and not in it', async () => {
  const list = renderToStaticMarkup(<DeviceList app={calling} devices={devices} chosen="" />);
  expect(list).toContain('aria-label="Control Pixel 8"');
  expect(list).toContain('aria-label="Control ThinkPad X1"');
  expect(list).toContain('aria-label="Call karim"');
  for (const button of list.split('<button').slice(1)) expect(button.split('</button>').length).toBe(2);
  expect(await asked(QuickControl({ device: named('Pixel 8'), app: calling }))).toEqual([['liveStart', named('Pixel 8').id, 'control']]);
  expect(await asked(QuickControl({ device: named('ThinkPad X1'), app }))).toEqual([['connect', named('ThinkPad X1').id]]);
});

test('a friend is called by their key, and not where it cannot be done', async () => {
  const [karim, samira] = app.hub!.friends!;
  expect(await asked(QuickCall({ person: karim!, app }))).toEqual([['callStart', karim!.key]]);
  expect(QuickCall({ person: samira!, app })).toBeNull();
  const net = (on: boolean) => ({ ...app, hub: { ...app.hub!, services: { ...app.hub!.services, net: { ...app.hub!.services.net!, on } } } });
  const away = { ...karim!, online: false };
  expect(off(QuickCall({ person: away, app: net(false) }))).toBe(true);
  expect(off(QuickCall({ person: away, app: net(true) }))).toBe(false);
  const busy = { ...app, hub: { ...app.hub!, services: { ...app.hub!.services, call: { state: 'open' }, live: { state: 'idle' } } } } as unknown as AppState;
  expect(off(QuickCall({ person: karim!, app: busy }))).toBe(true);
  expect(off(QuickControl({ device: named('Pixel 8'), app: busy }))).toBe(false);
  const busyLive = { ...app, hub: { ...app.hub!, services: { ...app.hub!.services, call: { state: 'idle' }, live: { state: 'open' } } } } as unknown as AppState;
  expect(off(QuickControl({ device: named('Pixel 8'), app: busyLive }))).toBe(true);
  expect(QuickControl({ device: { ...named('Pixel 8'), removed: true }, app: calling })).toBeNull();
});

test('a phone can be seen live or controlled, and a friend’s devices can be from their page', async () => {
  expect(deviceTiles(named('Pixel 8'), calling.hub!.services).find((tile) => tile.action === 'live')!.label).toBe('See live');
  expect(deviceTiles(named('Pixel 8'), calling.hub!.services).find((tile) => tile.action === 'control')!.label).toBe('Control');
  const karim = app.hub!.friends![0]!;
  const theirs = devices.map((device) => (device.name === 'Karim’s Galaxy' ? { ...device, type: 'desktop' } : device));
  const page = renderToStaticMarkup(<PersonPage app={app} person={karim} devices={theirs} />);
  expect(page).toContain('>Call</span>');
  expect(page).toContain('aria-label="Control Karim’s Galaxy"');
  const galaxy = named('Karim’s Galaxy');
  expect(deviceTiles(galaxy, calling.hub!.services).find((tile) => tile.action === 'live')!.label).toBe('See live');
  expect(deviceTiles(galaxy, calling.hub!.services).find((tile) => tile.action === 'control')!.label).toBe('Control');
  expect(renderToStaticMarkup(<PersonPage app={calling} person={karim} devices={devices} />)).toContain('aria-label="Control Karim’s Galaxy"');
  expect(await asked(QuickControl({ device: galaxy, app: calling }))).toEqual([['liveStart', galaxy.id, 'control']]);
  expect(QuickControl({ device: named('Nokia G42'), app: calling })).toBeNull();
});

test('an own device has a paste button on its row and a tile on its page, off while away', () => {
  const list = renderToStaticMarkup(<DeviceList app={app} devices={devices} chosen="" />);
  expect(list).toContain('aria-label="Paste to Pixel 8&#x27;s clipboard"');
  expect(list).not.toContain('Paste to Karim');
  expect(renderToStaticMarkup(<DevicePage app={app} device={named('Pixel 8')} />)).toContain('data-action="paste"');
  expect(renderToStaticMarkup(<DevicePage app={app} device={named('Karim’s Galaxy')} />)).not.toContain('data-action="paste"');
  const away = renderToStaticMarkup(<QuickPaste app={app} device={{ ...named('Pixel 8'), online: false }} />);
  expect(away).toContain('disabled');
});

test('a paste says how it went', () => {
  expect(pasteWords('', 'Pixel 8')).toBe('Pasted to Pixel 8');
  expect(pasteWords('empty', 'Pixel 8')).toBe('The clipboard is empty.');
  expect(pasteWords('limit', 'Pixel 8')).toBe('This is too large for the clipboard.');
  for (const why of ['unpaired', 'invalid', 'unsupported']) expect(pasteWords(why, 'Pixel 8')).toContain('Update the app');
  expect(pasteWords('unavailable', 'Pixel 8')).toBe('It could not be pasted on Pixel 8.');
});

test('the clipboard goes to the host as text or as a file that does not stay', async () => {
  const runtime = mkdtempSync(join(tmpdir(), 'clip-'));
  const calls: Record<string, unknown>[] = [];
  let seen = '';
  const deps = (picture: Buffer | null, text: string) => ({
    runtime, text: async () => text,
    picture: async () => (picture ? { type: 'image/png' as const, bytes: picture } : null),
    call: async ({ body }: { body?: Record<string, unknown> }) => {
      calls.push(body!);
      if (body!.path) seen = `${readFileSync(String(body!.path), 'utf8')} ${statSync(String(body!.path)).mode & 0o777}`;
      return { send: 'a'.repeat(16) };
    },
  });
  const id = '1'.repeat(32);
  expect(await clipSend(id, deps(null, ''))).toEqual({ why: 'empty' });
  expect(await clipSend(id, deps(null, 'x'.repeat(262_145)))).toEqual({ why: 'large' });
  expect(await clipSend(id, deps(Buffer.alloc(12 * 1024 * 1024 + 1), ''))).toEqual({ why: 'large' });
  expect(calls).toEqual([]);
  expect(await clipSend(id, deps(null, 'hi'))).toEqual({ send: 'a'.repeat(16) });
  expect(calls[0]).toEqual({ id, type: 'text/plain', data: 'aGk=' });
  await clipSend(id, deps(Buffer.from('PNG'), 'ignored'));
  expect(seen).toBe('PNG 384');
  expect(existsSync(String(calls[1]!.path))).toBe(false);
  expect(await clipSend('../x', deps(null, 'hi')).catch((error: Error) => error.message)).toBe('Invalid request.');
  rmSync(runtime, { recursive: true, force: true });
});

// The rows of the first code of tests/fixtures/invite.json, as `shared/MiniQr` of the host makes them.
const MY_CODE = 'lightsout://me/AQARIjNEVWZ3iJmqu8zd7v9rMaaABWFsaWNlEEFsaWNlJ3MgY29tcHV0ZXIDwKgBFB0VZFoBAh0VywBxB5yvAaGhoaGhoaGhoaGhoaGhoaHGM2QEoCi3CYRv';
const MY_ROWS = [
  '111111100101001100101110111111100100101111111',
  '100000101100001100101010001001101101001000001',
  '101110101110000101010110010011001001001011101',
  '101110100111000100010110001001000101101011101',
  '101110101010101100001111101101100111101011101',
  '100000101101011011111000110100101000001000001',
  '111111101010101010101010101010101010101111111',
  '000000001100010111111000100110100111000000000',
  '110100110110100110011111110110110000101110110',
  '011001011000100101000011000110000000010011011',
  '110111101101001101000011110001010001110110001',
  '011110011010110100001001010111111000010110000',
  '001101110011001001100000101111011110101111011',
  '011110011110011011000000010000010010000011100',
  '101110111101111011110100101101000101111011110',
  '000011000111111000000000010011011111101110011',
  '110011110001100000101000101101101100100001001',
  '001010001111011011011011001001000001001110010',
  '110001111001101000011011101001001001100000111',
  '000000001110100001110011111101001101000110010',
  '110011111110110101111111111110110110111110101',
  '001110001001100000111000100100001000100010010',
  '000110101000011101011010110010100111101010101',
  '001010001100101110101000111011000110100011010',
  '110111111110101111001111111011101000111111001',
  '001110000000110111011111010101001010000010001',
  '101110110011001111101011000110001011010001010',
  '100011010010111100100010010110011001100100010',
  '011011110100101111110101001101001010000111100',
  '010111001101001100010110001011011000001100011',
  '101011100101010000100111001110000010111011011',
  '010000000110001110010011000001110001101010011',
  '101111101000111011101110101111110001010011010',
  '101111010101010010001100100010001000111001111',
  '000010111111110011011011001101001000101110001',
  '011110011000011011000001010100110100100011000',
  '100110110011011101101111101110111110111110111',
  '000000001110000111101000110010011010100010101',
  '111111101011100110001010100011010000101010010',
  '100000100100000111101000100011100000100010001',
  '101110100010111101011111100000001101111111010',
  '101110101101101100000100101101010001101011011',
  '101110100110000111101101101110011111111110000',
  '100000101110110110100011010100100110000010000',
  '111111101111110110110110111110010111001111010',
];

/** A picture of `width` x `height` with the code `side` px wide in its middle, on the colour of a chat. */
function screenshot(width: number, height: number, side: number, { inverted = false, rows = MY_ROWS } = {}): Pixels {
  const data = new Uint8ClampedArray(width * height * 4).fill(255);
  const grey = (x: number, y: number, value: number) => data.fill(value, (y * width + x) * 4, (y * width + x) * 4 + 3);
  const cell = side / (rows.length + 8);
  const left = Math.floor((width - side) / 2);
  const top = Math.floor((height - side) / 2);
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const column = Math.floor((x - left) / cell) - 4;
      const row = Math.floor((y - top) / cell) - 4;
      const inCode = x >= left && x < left + side && y >= top && y < top + side;
      let value = inCode ? 255 : 40 + (Math.floor(y / 60) % 2) * 30;
      if (inCode && rows[row]?.[column] === '1') value = 0;
      grey(x, y, inverted ? 255 - value : value);
    }
  }
  return { data, width, height };
}

test('a QR code is read from a picture: plain, small in a chat screenshot, inverted', async () => {
  const sides: number[] = [];
  const draw = (pixels: Pixels): Draw => async (_blob, side) => { sides.push(side); return pixels; };
  const blob = new Blob(['picture']);
  expect(await readQr(blob, draw(screenshot(424, 424, 424)))).toBe(MY_CODE);
  expect(await readQr(blob, draw(screenshot(600, 1000, 240)))).toBe(MY_CODE);
  expect(await readQr(blob, draw(screenshot(424, 424, 424, { inverted: true })))).toBe(MY_CODE);
  expect(sides).toEqual([1600, 1600, 1600]);
  sides.length = 0;
  expect(await readQr(blob, draw(screenshot(400, 700, 300, { rows: [] })))).toBeNull();
  expect(sides).toEqual([1600, 800]);
  expect(await readQr(blob, async () => { throw new Error('not a picture'); })).toBeNull();
  expect(await readQr({ size: 21 * 1024 * 1024 } as Blob, draw(screenshot(424, 424, 424)))).toBeNull();
});

test('a person is added by a code or by username; a phone code is not opened by itself', () => {
  expect(codeName(MY_CODE)).toBe('Alice\'s computer');
  expect(codeName('lightsout://me/???')).toBe('');
  expect(asksAtOnce('lightsout://add?v=1&k=f')).toBe(true);
  expect(asksAtOnce(MY_CODE)).toBe(false);
  expect(asksAtOnce(' lightsout://a dd?v=1&k=f')).toBe(true); // the host drops white space
  const html = renderToStaticMarkup(<AddPerson app={app} onClose={() => {}} />);
  for (const words of ['Add a person', 'Code', 'Username', 'Lightsout code', 'Paste', 'Load a QR picture']) expect(html).toContain(words);
  expect(renderToStaticMarkup(<DeviceList app={app} devices={devices} chosen="" />)).toContain('Copy my code');
});
