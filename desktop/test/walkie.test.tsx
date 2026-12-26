import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import { createLeaving } from '../src/main/leaving.ts';
import type { AppState, Member, Walkie } from '../src/shared/api.ts';
import { knownDevices } from '../src/ui/devices/deviceModel.ts';
import { WalkieList } from '../src/ui/walkie/Lobby.tsx';
import { WalkiePage, noteText } from '../src/ui/walkie/Walkie.tsx';
import { initials, inviteRows } from '../src/ui/walkie/inviteRows.ts';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const devices = knownDevices(app.hub, app.nearby);
const walkie = app.hub!.services.walkie!;
const member = (n: number, callsign: string, you = false): Member => ({ n, callsign, you });
const inside: Walkie = {
  ...walkie, channels: [],
  channel: { id: '8'.repeat(16), name: 'Garden', owner: true, joining: false, floor: 2, talking: false, level: 50, members: [member(1, 'studio', true), member(2, 'Pixel 8')] },
};

test('who can be invited comes first, then asked, inside and offline', () => {
  const laptop = devices.find((device) => device.name === 'ThinkPad X1')!;
  expect(inviteRows(devices, inside.channel!.members, [laptop.id]).map((row) => [row.name, row.state])).toEqual([
    ['Karim’s Galaxy', 'can'], ['ThinkPad X1', 'asked'], ['Pixel 8', 'inside'], ['Living room', 'offline'], ['Samira’s laptop', 'offline'],
  ]);
});

test('a friend is inside under its user name too, a stranger is never listed, and an own device needs its own name', () => {
  const rows = inviteRows(devices, [member(2, 'Karim'), member(3, 'faycal')], []);
  expect(rows.find((row) => row.name === 'Karim’s Galaxy')?.state).toBe('inside');
  expect(rows.find((row) => row.name === 'Pixel 8')?.state).toBe('can');
  expect(rows.some((row) => row.name === 'Nokia G42')).toBe(false);
});

test('a long name is compared as far as a callsign goes', () => {
  const long = { ...devices[0]!, name: 'The computer in the living room' };
  expect(inviteRows([long], [member(2, 'The computer in ')], [])[0]?.state).toBe('inside');
});

test('two letters stand for a member', () => {
  expect(['Karim’s Galaxy', 'studio', 'x', '', '山田'].map(initials)).toEqual(['KG', 'ST', 'X', '?', '山田']);
});

test('in a channel the key, Invite and Leave are there', () => {
  const page = renderToStaticMarkup(<WalkiePage walkie={inside} devices={devices} />);
  for (const word of ['Garden', 'Hold to talk', 'Pixel 8 is speaking.', 'Invite', 'Leave', 'Remove Pixel 8 from the channel']) expect(page, word).toContain(word);
  expect(page).not.toContain('Remove studio');
  const guest = { ...inside, channel: { ...inside.channel!, owner: false } };
  expect(renderToStaticMarkup(<WalkiePage walkie={guest} devices={devices} />)).not.toContain('Remove Pixel 8');
});

test('outside, channels in reach can be joined, and why the last one ended is said', () => {
  const list = renderToStaticMarkup(<WalkieList walkie={walkie} />);
  for (const word of ['Kitchen', 'Join', 'Open a channel']) expect(list, word).toContain(word);
  expect(noteText({ ...walkie, note: 'kicked' })).toBe('You were removed from the channel.');
  expect(noteText({ ...walkie, note: 'busy' })).toBe('');
  expect(renderToStaticMarkup(<WalkiePage walkie={{ ...walkie, on: false }} devices={devices} />)).toContain('Turn on');
});

test('what a window began is ended when it goes, and only that', () => {
  const leaving = createLeaving();
  leaving.note('remoteOpen', ['a', 'remote'], {});
  leaving.note('remoteOpen', ['b', 'remote'], {});
  leaving.note('remoteClose', ['a'], {});
  leaving.note('walkieTalk', [true], {});
  leaving.note('chatOpen', ['c'], {});
  leaving.note('chatOpen', [''], {});
  leaving.note('screenShoot', ['d'], { channel: 'e' });
  expect(leaving.take()).toEqual([['remoteClose', 'b'], ['walkieTalk', false], ['screenDrop', 'e']]);
  expect(leaving.take()).toEqual([]);
});
