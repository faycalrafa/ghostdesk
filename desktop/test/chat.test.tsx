import { expect, test } from 'bun:test';
import { readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { renderToStaticMarkup } from 'react-dom/server';

import { linkOf, webAddress } from '../src/main/system.ts';
import type { AppState } from '../src/shared/api.ts';
import { ChatList, chatEntries } from '../src/ui/chat/ChatList.tsx';
import { ThreadPage } from '../src/ui/chat/Thread.tsx';
import { knownDevices } from '../src/ui/devices/deviceModel.ts';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const devices = knownDevices(app.hub, app.nearby);
const chat = app.hub!.services.chat!;

test('conversations come newest first, then who one can write to', () => {
  const { open, others } = chatEntries(chat.threads, devices);
  expect(open.map((entry) => entry.name)).toEqual(['Karim’s Galaxy', 'Pixel 8', 'Samira’s laptop', 'Nokia G42']);
  expect(others.map((entry) => entry.name)).toEqual(['ThinkPad X1', 'Living room']);
});

test('a thread stays when its device is gone', () => {
  const gone = { ...chat.threads[0]!, id: '9'.repeat(32), name: 'Old phone', unread: 0, blocked: true, last: null };
  expect(chatEntries([gone], devices).open[0]?.name).toBe('Old phone');
});

test('text of another device is text', () => {
  const evil = structuredClone(app);
  evil.hub!.services.chat!.threads[0]!.last!.text = '<img src=x onerror=alert(1)>';
  evil.hub!.services.chat!.open.messages[0]!.text = '<script>x</script> javascript:alert(1)';
  const list = renderToStaticMarkup(<ChatList app={evil} devices={devices} chosen="" />);
  const page = renderToStaticMarkup(<ThreadPage app={evil} entry={chatEntries(evil.hub!.services.chat!.threads, devices).open[0]!} />);
  expect(list).toContain('&lt;img');
  expect(page).toContain('&lt;script&gt;');
  expect(list + page).not.toMatch(/<(img|script|a) |href=/);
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
