import { expect, test } from 'bun:test';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { renderToStaticMarkup } from 'react-dom/server';

import { createLeaving } from '../src/main/leaving.ts';
import { LiveStrip, TalkLine, TalkStrip, endedText, talkPhase } from '../src/ui/chat/TalkStrip.tsx';
import type { AppState, Member, Walkie } from '../src/shared/api.ts';
import { askWords, knownDevices } from '../src/ui/devices/deviceModel.ts';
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
  const off = renderToStaticMarkup(<WalkieList walkie={{ ...walkie, on: false }} />);
  for (const word of ['Open a channel', 'Kitchen', 'Tell me about new channels nearby']) expect(off, word).toContain(word);
  expect(renderToStaticMarkup(<WalkiePage walkie={{ ...walkie, on: false }} devices={devices} />)).not.toContain('Turn on');
});

test('a locked channel is asked for, and a refusal names who refused', () => {
  const shut = { ...walkie, channels: walkie.channels.map((found) => ({ ...found, locked: true })) };
  expect(renderToStaticMarkup(<WalkieList walkie={shut} />)).toContain('Ask to join');
  const waiting = { ...inside, by: 'Karim', channel: { ...inside.channel!, owner: false, joining: true, locked: true } };
  expect(renderToStaticMarkup(<WalkiePage walkie={waiting} devices={devices} />)).toContain('Waiting for Karim…');
  expect(noteText({ ...walkie, note: 'declined', by: 'Karim' })).toBe('Karim did not let you in.');
  expect(noteText({ ...walkie, note: 'timeout', by: 'Karim' })).toBe('Karim did not let you in.');
  expect(noteText({ ...walkie, note: 'declined' })).toBe('The request was not allowed.');
});

test('the owner can lock, and sees the code of a stranger', () => {
  const channel = { ...inside.channel!, locked: true, members: [member(1, 'studio', true), { ...member(2, 'Pixel 8'), code: '1234 5678' }] };
  const page = renderToStaticMarkup(<WalkiePage walkie={{ ...inside, channel }} devices={devices} />);
  for (const word of ['Ask me before someone joins', 'checked=""', '1234 5678']) expect(page, word).toContain(word);
  expect(renderToStaticMarkup(<WalkiePage walkie={{ ...inside, channel: { ...channel, owner: false } }} devices={devices} />)).not.toContain('Ask me before');
});

test('the owner is asked about a join by callsign and channel', () => {
  const prompt = { id: 'p', service: 'walkie', device: 'd', code: '1234 5678', name: 'phone', user: '', type: 'phone', form: '', relation: 'stranger' as const, args: '{"op":"join","callsign":"Zed"}' };
  const words = askWords({ kind: 'prompt', id: 'p', prompt }, app.nearby, String, 'Garden');
  expect([words.title, words.yes, words.no]).toEqual(['Zed wants to join Garden', 'Let in', 'Refuse']);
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

const talk = (over: Partial<NonNullable<Walkie['channel']>> = {}): Walkie => ({ ...inside, on: false, channel: { ...inside.channel!, direct: 'd4', floor: 0, ...over } });
const strip = (walkie: Walkie, online = true) => renderToStaticMarkup(<LiveStrip name="Karim" online={online} walkie={walkie} onEnd={() => {}} />);

test('the strip of a live talk says where it stands, also with the walkie-talkie off', () => {
  const alone = talk({ members: [member(1, 'studio', true)] });
  expect(talkPhase(alone, false)).toBe('asking');
  expect(strip(alone)).toContain('Asking Karim…');
  expect(strip(alone)).toContain('disabled=""');
  expect(strip(talk())).toContain('Hold to talk');
  expect(strip(talk())).not.toContain('disabled=""');
  expect(strip(talk({ floor: 1, talking: true }))).toMatch(/talkWords warn[^>]*>Karim can hear you/);
  expect(strip(talk({ floor: 2 }))).toContain('Karim is talking');
  expect(talkPhase(talk({ owner: false, members: [] }), false)).toBe('ready');
  const offline = strip(talk(), false);
  expect(offline).toContain('Offline');
  expect(offline).toContain('disabled=""');
});

test('an ended talk says why the other side ended it', () => {
  expect(endedText('declined', 'Karim')).toBe('The request was not allowed.');
  expect(endedText('off', 'Karim')).toBe('Karim has live talk off');
  expect(endedText('ended', 'Karim')).toBe('Ended');
});

test('the strip stands only in the talk of its contact, and a line leads back to it', () => {
  expect(renderToStaticMarkup(<TalkStrip id="other" name="Karim" online walkie={talk()} />)).toBe('');
  expect(renderToStaticMarkup(<TalkStrip id="d4" name="Karim" online walkie={talk()} />)).toContain('talkStrip');
  const line = renderToStaticMarkup(<TalkLine id="d4" name="Karim" />);
  expect(line).toContain('Talk live · Karim');
  expect(line).toContain('Back');
});

test('a live talk is no channel of the Channels page', () => {
  expect(renderToStaticMarkup(<WalkiePage walkie={{ ...talk(), on: true }} devices={devices} />)).not.toContain('talkKey');
  const list = renderToStaticMarkup(<WalkieList walkie={{ ...walkie, channel: talk().channel }} />);
  expect(list).not.toContain('Open a channel');
  expect(list).not.toContain('Garden');
});

test('the walkie-talkie has no colour of its own', () => {
  const css = readFileSync(join(import.meta.dirname, '../src/ui/walkie/walkie.css'), 'utf8');
  expect(css).not.toMatch(/#[0-9a-f]{3,8}\b|\b(rgba?|hsla?|oklch)\(|box-shadow|gradient/i);
});
