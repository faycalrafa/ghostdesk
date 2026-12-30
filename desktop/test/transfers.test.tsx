import { expect, test } from 'bun:test';

import { renderToStaticMarkup } from 'react-dom/server';

import { runningCount, sortTransfers, timeText, transferActions, transferLine } from '../src/ui/transfers/transfersModel.ts';
import { TransfersPage } from '../src/ui/transfers/Transfers.tsx';
import { FileRow } from '../src/ui/chat/Media.tsx';
import { buildCall } from '../src/main/calls.ts';
import type { AppState, Chat, ChatMessage, TransferEntry } from '../src/shared/api.ts';
import sample from './sample-state.json';

const base: TransferEntry = {
  id: '1', kind: 'send', out: true, peer: 'p', name: 'f.bin', count: 1,
  size: 100, done: 50, state: 'done', by: '', why: '', at: 10, end: 20,
};

test('sortTransfers puts active entries before finished ones', () => {
  const list: TransferEntry[] = [
    { ...base, id: 'd', state: 'done', end: 99 },
    { ...base, id: 'w', state: 'waiting', at: 5 },
    { ...base, id: 'r', state: 'running', at: 1 },
    { ...base, id: 'p', state: 'paused', at: 2 },
  ];
  expect(sortTransfers(list).map((e) => e.id)).toEqual(['r', 'w', 'p', 'd']);
  expect(runningCount(list)).toBe(2);
});

test('what a line says in each state', () => {
  const line = (more: Partial<TransferEntry>) => transferLine({ ...base, ...more }, 'Pixel', 10_000);
  expect(line({ state: 'running', at: 0, done: 1 << 20, size: 121 << 20, speed: 1 << 20 })).toMatch(/^Sending to Pixel · 1.* \/ 1.*\/s · 2 min left$/);
  expect(line({ state: 'running', at: 9000, speed: 5 })).not.toContain('left'); // not before 3 s
  expect(line({ state: 'waiting' })).toContain('Waiting for Pixel');
  expect(line({ state: 'paused', by: 'them' })).toBe('Pixel paused this');
  expect(line({ state: 'paused', by: 'me' })).toContain('Paused at');
  expect(line({ state: 'failed', why: 'changed' })).toBe('The file changed. Send it again.');
  expect(line({ state: 'cancelled' })).toBe('Cancelled');
  expect([timeText(0.2), timeText(61), timeText(7200)]).toEqual(['1 sec', '2 min', '2 hr']);
});

test('only what an entry can do is offered', () => {
  const can = (more: Partial<TransferEntry>) => Object.entries(transferActions({ ...base, ...more })).filter(([, on]) => on).map(([name]) => name);
  expect(can({ state: 'running' })).toEqual(['pause', 'cancel']);
  expect(can({ state: 'paused', by: 'me' })).toEqual(['resume', 'cancel']);
  expect(can({ state: 'running', kind: 'folder' })).toEqual(['cancel']);
  expect(can({ state: 'running', kind: 'chat', out: true })).toEqual(['pause']);
  expect(can({ state: 'failed' })).toEqual(['again', 'remove']);
  expect(can({ state: 'failed', out: false })).toEqual(['remove']); // the other device has the files
  expect(can({ state: 'done', out: false, here: true })).toEqual(['show', 'remove']);
});

test('the page lists transfers with names as text, and is there when empty', () => {
  const app = structuredClone(sample) as unknown as AppState;
  app.hub!.services.transfers = { list: [{ ...base, name: '<b>x</b>', state: 'running', count: 3 }] };
  const html = renderToStaticMarkup(<TransfersPage app={app} />);
  expect(html).toContain('&lt;b&gt;x');
  expect(html).toContain('aria-label="Pause"');
  app.hub!.services.transfers = { list: [] };
  expect(renderToStaticMarkup(<TransfersPage app={app} />)).toContain('No transfers yet');
});

test('a file in a chat can be paused at both ends', () => {
  const message = (out: boolean) => ({ id: 'm', out, file: { name: 'a.zip', mime: '', size: 5 << 20, holder: 'h' } }) as unknown as ChatMessage;
  const row = (out: boolean, chat: object) => renderToStaticMarkup(<FileRow contact="c" message={message(out)} name="Lea" chat={{ fetches: [], ...chat } as unknown as Chat} />);
  const fetch = { message: 'm', done: 1 << 20, total: 5 << 20, why: '', speed: 0 };
  expect(row(false, { fetches: [{ ...fetch, state: 'running', by: '' }] })).toContain('aria-label="Pause"');
  expect(row(false, { fetches: [{ ...fetch, state: 'paused', by: 'me' }] })).toContain('aria-label="Continue"');
  expect(row(false, { fetches: [{ ...fetch, state: 'paused', by: 'them' }] })).toContain('Lea paused this');
  expect(row(false, { fetches: [{ ...fetch, done: 0, state: 'waiting', again: true }] })).toContain('Started again');
  expect(row(true, { sends: [{ ...fetch, state: 'running', by: '' }] })).toContain('aria-label="Pause"');
  expect(row(true, { sends: [{ ...fetch, state: 'paused', by: 'me' }] })).toContain('aria-label="Continue"');
  const id = 'a'.repeat(32), m = 'b'.repeat(32);
  expect(buildCall('chatSendPause', [id, m])).toEqual({ path: '/api/hub/chat/send-pause', method: 'POST', body: { id, message: m } });
  expect(buildCall('folderLook', []).path).toBe('/api/hub/folder/look');
});
