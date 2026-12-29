import { expect, test } from 'bun:test';
import { readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { renderToStaticMarkup } from 'react-dom/server';

import { linkOf, webAddress } from '../src/main/system.ts';
import type { AppState, Chat, ChatMessage } from '../src/shared/api.ts';
import { ChatList, askText, chatEntries } from '../src/ui/chat/ChatList.tsx';
import { ThreadPage } from '../src/ui/chat/Thread.tsx';
import { fitting } from '../src/ui/chat/Composer.tsx';
import { FileRow } from '../src/ui/chat/Media.tsx';
import { faceOf } from '../src/ui/parts/Face.ts';
import { size } from '../src/ui/format.ts';
import { FILES_AT_ONCE, within } from '../src/ui/chat/photo.ts';
import emoji from '../../web/emoji.json';
import { contactOf, knownDevices } from '../src/ui/devices/deviceModel.ts';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const devices = knownDevices(app.hub, app.nearby);
const chat = app.hub!.services.chat!;

const page = (state: AppState) => renderToStaticMarkup(<ThreadPage app={state} entry={chatEntries(state.hub!.services.chat!.threads, devices).open[0]!} />);

test('conversations come newest first, then who one can write to, and one’s own devices are nowhere', () => {
  const { open, others } = chatEntries(chat.threads, devices);
  expect(open.map((entry) => entry.name)).toEqual(['Karim’s Galaxy', 'Samira’s laptop', 'Nokia G42']);
  expect(others).toEqual([]);
  const fresh = chatEntries([], devices);
  expect(fresh.open).toEqual([]);
  expect(fresh.others.map((entry) => entry.name)).toEqual(['karim', 'Samira’s laptop']);
});

test('a person’s device in reach is not listed beside the person', () => {
  const person = { ...chat.threads[0]!, id: '9'.repeat(32), name: 'karim' };
  const { open, others } = chatEntries([person], devices);
  expect(open.map((entry) => [entry.name, entry.device?.name])).toEqual([['karim', 'Karim’s Galaxy']]);
  expect(others.map((entry) => entry.name)).not.toContain('Karim’s Galaxy');
});

test('an offline device on a contact’s card is not offered as somebody new, and leads to that contact', () => {
  const away = { ...devices[0]!, id: 'e'.repeat(32), name: 'Karim’s old tablet', relation: 'friend' as const, online: false };
  const person = { ...chat.threads[0]!, id: '9'.repeat(32), devices: [], ids: ['9'.repeat(32), away.id] };
  expect(chatEntries([], [away]).others).toHaveLength(1);
  expect(chatEntries([person], [away]).others).toEqual([]);
  expect(contactOf([person], away.id)).toBe(person.id);
});

test('somebody not written to yet is one entry with the username, however many devices are near', () => {
  const near = { ...devices[0]!, id: 'e'.repeat(32), name: 'Pixel 5', user: 'karim', person: '9'.repeat(32), relation: 'friend' as const, online: false };
  const others = chatEntries([], [near, { ...near, id: 'f'.repeat(32), name: 'Laptop', online: true }]).others;
  expect(others.map((entry) => [entry.name, entry.device?.name])).toEqual([['karim', 'Laptop']]);
});

test('an ask reads as a sentence that says who asked for what', () => {
  const ask = { ...chat.open.messages[0]!, kind: 'ask' as const, text: 'screen' };
  expect(askText({ ...ask, out: true }, 'Samira')).toBe("You asked to see Samira's screen");
  expect(askText({ ...ask, out: false }, 'Samira')).toBe('Samira asked to see your screen');
});

test('only what a device in reach can do is offered: nothing for a stranger, control for a computer', () => {
  const phone = { ...devices[0]!, type: 'phone', relation: 'friend' as const, online: true, removed: false };
  expect(fitting([phone], 'control')).toEqual([]);
  expect(fitting([phone], 'screen')).toHaveLength(1);
  expect(fitting([{ ...phone, relation: 'stranger' as const }], 'folders')).toEqual([]);
  expect(fitting([{ ...phone, online: false }], 'folders')).toEqual([]);
});

test('every kind of message is drawn', () => {
  const html = page(app);
  for (const words of [
    'Are you coming tonight?', 'aria-label="Photo hall.jpg"', 'Cables and adapters.pdf', 'Rehearsal.mp4', '0:12', 'asked to open your shared folders', '🎉🙌', 'No longer available',
    'I will bring both.', 'class="quote"', 'class="reactions"',
  ]) expect(html, words).toContain(words);
  for (const name of ['Waiting', 'On your computer', 'Delivered', 'Read']) expect(html, name).toContain(`role="img" aria-label="${name}"`);
  expect(html).not.toContain('18181818');
  expect(html).not.toContain('<a ');
});

test('a reaction is never a bubble, and a deleted message is not shown', () => {
  const state = structuredClone(app);
  const open = state.hub!.services.chat!.open;
  open.messages.push({ id: '7'.repeat(32), out: false, text: '🫠', at: open.messages.at(-1)!.at, state: 'read', kind: 'react' });
  open.messages.push({ id: '8'.repeat(32), out: false, text: 'taken back', at: open.messages.at(-1)!.at, state: 'read', gone: true });
  expect(page(state)).not.toMatch(/🫠|taken back/);
});

test('an app of version 1 gets text only, and a blocked person nothing', () => {
  const old = structuredClone(app);
  old.hub!.services.chat!.threads[0]!.v2 = false;
  expect(page(old)).toContain('Update the app on');
  expect(page(old)).not.toMatch(/aria-label="(Attach|Record a voice message|React)"/);
  const blocked = structuredClone(app);
  blocked.hub!.services.chat!.threads[0]!.blocked = true;
  expect(page(blocked)).toContain('You blocked this device.');
  expect(page(blocked)).toMatch(/<textarea[^>]*disabled=""/);
});

test('recording takes the place of the writing box', () => {
  const state = structuredClone(app);
  state.hub!.services.chat!.recording = { id: state.hub!.services.chat!.threads[0]!.id, ms: 7000, level: 40 };
  const html = page(state);
  expect(html).toContain('0:07');
  expect(html).toContain('aria-label="Throw away"');
  expect(html).not.toContain('<textarea');
});

test('a large picture sent as a file shows its small picture, and no longer once it is lost', () => {
  const offer = (more: object) => ({ id: '5'.repeat(32), out: false, text: '', at: 1, state: 'read', kind: 'file', mine: '', theirs: '',
    file: { name: 'poster.png', mime: 'image/png', size: 5_000_000, holder: '6'.repeat(32), thumb: '/9j/AAAA', here: false, saved: false }, ...more }) as unknown as ChatMessage;
  const row = (more = {}) => renderToStaticMarkup(<FileRow contact={'7'.repeat(32)} message={offer(more)} chat={chat} name="Samira" />);
  expect(row()).toContain('src="data:image/jpeg;base64,/9j/AAAA"');
  expect(row({ lost: true })).not.toContain('<img');
});

test('a fetch row shows waiting, paused, running with and without speed, and failure reasons', () => {
  const id = '5'.repeat(32);
  const longName = 'A'.repeat(60);
  const offer = { id, out: false, text: '', at: 1, state: 'read', kind: 'file', mine: '', theirs: '',
    file: { name: 'archive.tar', mime: 'application/x-tar', size: 5_000_000, holder: '6'.repeat(32), here: false, saved: false } } as unknown as ChatMessage;
  const row = (fetch: object, who = 'Samira') => renderToStaticMarkup(
    <FileRow contact={'7'.repeat(32)} message={offer} chat={{ ...chat, fetches: [{ message: id, ...fetch } as Chat['fetches'][number]] }} name={who} />,
  );
  const done = size(1_000_000), total = size(5_000_000), speed = size(524_288);
  expect(row({ done: 0, total: 5_000_000, state: 'waiting', why: '', speed: 0 })).toContain("Waiting for Samira&#x27;s device");
  expect(row({ done: 1_000_000, total: 5_000_000, state: 'waiting', why: '', speed: 0 })).toContain(`Paused at ${done}. Waiting for Samira&#x27;s device`);
  expect(row({ done: 1_000_000, total: 5_000_000, state: 'waiting', why: '', speed: 0 }, longName)).toContain(`Paused at ${done}. Waiting for ${longName}&#x27;s device`);
  expect(row({ done: 1_000_000, total: 5_000_000, state: 'running', why: '', speed: 0 })).toContain(`${done} / ${total}</span>`);
  expect(row({ done: 1_000_000, total: 5_000_000, state: 'running', why: '', speed: 524_288 })).toContain(`${done} / ${total} · ${speed}/s</span>`);
  expect(row({ done: 0, total: 5_000_000, state: 'failed', why: 'space', speed: 0 })).toContain('Not enough free space.');
  expect(row({ done: 0, total: 5_000_000, state: 'failed', why: 'storage', speed: 0 })).toContain('The file could not be saved.');
});

test('a photo is made at most 1600 wide, and the picker has eight groups', () => {
  expect(within(4000, 3000, 1600)).toEqual({ w: 1600, h: 1200 });
  expect(within(300, 200, 1600)).toEqual({ w: 300, h: 200 });
  expect(FILES_AT_ONCE).toBe(10);
  expect(emoji).toHaveLength(8);
  for (const group of emoji) expect(group.list.length >= 30 && group.list.length <= 40, group.id).toBe(true);
});

test('a thread stays when its device is gone', () => {
  const gone = { ...chat.threads[0]!, id: '9'.repeat(32), name: 'Old phone', unread: 0, blocked: true, last: null };
  expect(chatEntries([gone], devices).open[0]?.name).toBe('Old phone');
});

test('text of another device is text', () => {
  const evil = structuredClone(app);
  evil.hub!.services.chat!.threads[0]!.last!.text = '<img src=x onerror=alert(1)>';
  evil.hub!.services.chat!.open.messages[0]!.text = '<script>x</script> javascript:alert(1)';
  evil.hub!.services.chat!.open.messages.find((message) => message.file?.name === 'Cables and adapters.pdf')!.file!.name = '<a href=x>.pdf';
  const list = renderToStaticMarkup(<ChatList app={evil} devices={devices} chosen="" />);
  const shown = page(evil);
  expect(list).toContain('&lt;img');
  expect(shown).toContain('&lt;script&gt;');
  expect(shown).toContain('&lt;a href=x&gt;');
  expect(list + shown.replace(/<img src="data:image\/jpeg;base64,[^>]*>/g, '')).not.toMatch(/<(img|script|a) | href="/);
});

test('no page puts HTML into itself', () => {
  const root = join(import.meta.dirname, '../src/ui');
  const files = readdirSync(root, { recursive: true, encoding: 'utf8' }).filter((name) => /\.tsx?$/.test(name));
  expect(files.length).toBeGreaterThan(30);
  for (const name of files) {
    expect(readFileSync(join(root, name), 'utf8'), name).not.toMatch(/dangerouslySetInnerHTML|innerHTML|insertAdjacentHTML|\beval\(|document\.write/);
  }
});

test('an address is found by message and number, and only http and https open', () => {
  const id = chat.open.messages[2]!.id;
  expect(linkOf(app.hub, id, 0)).toBe('https://www.openstreetmap.org/#map=14/38.71/-9.14');
  expect(linkOf(app.hub, id, 1)).toBeNull();
  expect(linkOf(app.hub, 'nothing', 0)).toBeNull();
  for (const bad of ['javascript:alert(1)', 'file:///etc/passwd', 'smb://x', '']) expect(webAddress(bad), bad).toBeNull();
});

test('a person with a picture keeps the letter until it is there', () => {
  const state = structuredClone(app);
  state.hub!.services.chat!.threads[0]!.face = 'ab'.repeat(32);
  expect(page(state)).toMatch(/class="avatar"><span aria-hidden="true">/);
  expect(faceOf(state.hub, state.hub!.services.chat!.threads[0]!.id)).toBe('ab'.repeat(32));
  expect(faceOf(state.hub, 'f'.repeat(32))).toBe(undefined);
});
