import { afterEach, beforeEach, expect, test } from 'bun:test';
import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs';

import { buildCall, hubState, mediaOf, peersState, pictureOf } from '../src/main/calls.ts';
import { HostError, callHost, fetchMedia, fetchPicture, keyPath, sendPhoto } from '../src/main/host.ts';
import { followState } from '../src/main/state.ts';
import type { AppState } from '../src/shared/api.ts';
import { fakeHost } from './fakeHost.ts';
import type { Reply, Seen } from './fakeHost.ts';

const ID = '0123456789abcdef0123456789abcdef';
const PNG = Uint8Array.of(0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 1, 2);
const system = async () => ({ appVersion: '2.3.0', addresses: [], startAtLogin: false, packaged: false });

let host: Awaited<ReturnType<typeof fakeHost>>;
let answer: (seen: Seen) => Reply | null | Promise<Reply | null>;

beforeEach(async () => {
  answer = () => ({ body: '{}' });
  host = await fakeHost((seen) => answer(seen));
  process.env.GHOSTDESK_SETTINGS_PATH = host.settings;
});
afterEach(() => {
  host.stop();
  delete process.env.GHOSTDESK_SETTINGS_PATH;
});

const port = () => ({ port: host.port });

async function failure(work: Promise<unknown>): Promise<Error> {
  return work.then(() => { throw new Error('it did not fail'); }, (error: Error) => error);
}

test('a request carries the key, the Host and the equal Origin', async () => {
  await callHost(buildCall('chatSend', [ID, 'hello']), port());
  const seen = host.requests[0]!;
  expect(seen.method).toBe('POST');
  expect(seen.path).toBe('/api/hub/chat/send');
  expect(seen.headers['x-ghostdesk-local']).toBe(host.key);
  expect(seen.headers.host).toBe(`127.0.0.1:${host.port}`);
  expect(seen.headers.origin).toBe(`http://127.0.0.1:${host.port}`);
  expect(JSON.parse(seen.body)).toEqual({ id: ID, text: 'hello' });
});

test('the key is where the host puts it', () => {
  expect(keyPath({ GHOSTDESK_SETTINGS_PATH: '/x/y/settings.json' })).toBe('/x/y/local.key');
  expect(keyPath({ XDG_CONFIG_HOME: '/conf' })).toBe('/conf/ghostdesk/local.key');
});

test('unknown names and values that are not right are refused before anything is sent', () => {
  const bad: [string, unknown[]][] = [
    ['nothing', []], ['constructor', []], ['__proto__', []], ['chatOpen', ['../../status']], ['chatOpen', [`${ID}/x`]],
    ['chatSend', [ID, '']], ['chatSend', [ID, 'x'.repeat(4001)]], ['chatSend', [ID, 7]], ['prompt', [ID, 'yes']],
    ['directPort', [80]], ['disconnect', ['a/b']], ['disconnect', ['..']], ['nearbySend', [ID, ['relative']]],
    ['nearbySend', [ID, []]], ['remoteEvents', [ID, ['not base64!']]], ['castStart', [[], 'x']], ['shareLevel', [ID, 'root']],
    ['who', ['me']], ['folderPut', [ID, '', ['/a\0b']]],
  ];
  for (const [name, values] of bad) expect(() => buildCall(name, values), name).toThrow('Invalid request.');
  expect(() => pictureOf('../state')).toThrow();
  expect(host.requests).toHaveLength(0);
});

test('no error repeats the key or a passkey', async () => {
  answer = () => ({ status: 400, body: JSON.stringify({ error: `bad key ${host.key}` }) });
  expect(String(await failure(callHost(buildCall('directCode', []), port())))).not.toContain(host.key);
  answer = () => null;
  const dropped = await failure(callHost(buildCall('account', ['karim', 'another horse']), port()));
  expect(dropped).toBeInstanceOf(HostError);
  expect(`${dropped} ${dropped.stack} ${JSON.stringify(dropped)}`).not.toMatch(/another horse|ab12ab12/);
  let refused: unknown;
  try { buildCall('account', ['karim', 'a secret\0']); } catch (error) { refused = error; }
  expect(String((refused as Error).stack)).not.toContain('a secret');
});

test('the sentence of the host comes through', async () => {
  answer = () => ({ status: 409, body: '{"error":"A transfer is running."}' });
  const error = await failure(callHost(buildCall('folderCancel', []), port())) as HostError;
  expect([error.status, error.message]).toEqual([409, 'A transfer is running.']);
});

test('a picture is a PNG or nothing', async () => {
  answer = () => ({ type: 'image/png', body: PNG });
  expect(new Uint8Array(await fetchPicture(pictureOf(ID), port()))).toEqual(PNG);
  answer = () => ({ type: 'text/html', body: '<p>' });
  expect(await failure(fetchPicture(pictureOf(ID), port()))).toBeInstanceOf(HostError);
});

test('the state is followed, and from 0 again after a failure', async () => {
  const asked: string[] = [];
  const waits: number[] = [];
  let version = 40;
  answer = (seen) => {
    if (!seen.path.startsWith('/api/hub/state')) return { status: 503, body: '{}' };
    asked.push(seen.path);
    if (asked.length === 3 || asked.length === 4) return null;
    if (asked.length > 5) return new Promise(() => {});
    version += 1;
    return { body: JSON.stringify({ version, devices: [], prompts: [], services: {}, self: {} }) };
  };
  const seen: AppState[] = [];
  const follower = followState({
    get: (call, signal) => callHost(call, { ...port(), signal }),
    emit: (state) => seen.push(state),
    system,
    sleep: async (ms, signal) => {
      if (ms < 5000 && ms !== 2000 || asked.length === 4) waits.push(ms);
      if (!signal.aborted) await new Promise((done) => { setTimeout(done, 5); });
    },
  });
  while (asked.length < 6) await new Promise((done) => { setTimeout(done, 5); });
  follower.stop();
  expect(asked).toEqual([0, 41, 42, 0, 0, 43].map((since) => hubState(since).path));
  expect(waits[0]).toBe(1000);
  const connections = seen.map((state) => state.connection).filter((value, i, all) => value !== all[i - 1]);
  expect(connections).toEqual(['starting', 'up', 'down', 'up']);
});

test('the address of an allowed request is used once and never reaches the window', async () => {
  const access = { id: 'aaaaaaaaaaaaaaaa', peerId: ID, state: 'granted', incoming: false, url: 'http://192.168.1.4:7444/T/secret' };
  answer = (seen) => {
    if (seen.path.startsWith('/api/hub/state?since=0')) return { body: '{"version":1,"devices":[],"prompts":[],"services":{}}' };
    if (seen.path.startsWith('/api/nearby')) return { body: JSON.stringify({ devices: [], transfers: [], access: [access] }) };
    if (seen.path === '/api/status') return { body: '{}' };
    return new Promise(() => {});
  };
  const opened: string[] = [];
  const seen: AppState[] = [];
  const follower = followState({
    get: (call, signal) => callHost(call, { ...port(), signal }), emit: (state) => seen.push(state), system, granted: (url) => opened.push(url),
  });
  follower.expect(access.id);
  while (!opened.length) await new Promise((done) => { setTimeout(done, 5); });
  follower.refresh();
  await new Promise((done) => { setTimeout(done, 100); });
  follower.stop();
  expect(opened).toEqual([access.url]);
  expect(JSON.stringify(seen)).not.toContain('secret');
  expect(seen.at(-1)?.nearby?.access[0]?.state).toBe('granted');
});

test('copyControlUrl builds nearby connect call and peersState queries /api/peers', () => {
  expect(buildCall('copyControlUrl', [ID])).toEqual({ path: '/api/nearby/connect', method: 'POST', body: { id: ID } });
  expect(() => buildCall('copyControlUrl', ['bad-id'])).toThrow('Invalid request.');
  expect(peersState()).toEqual({ path: '/api/peers', method: 'GET', timeoutMs: 10_000 });
});

test('expect with copy action delivers grant url once with copy action and polls peers', async () => {
  const access = { id: 'bbbbbbbbbbbbbbbb', peerId: ID, state: 'granted', incoming: false, url: 'http://100.64.0.2:7444/t/copysecret' };
  const peer = {
    id: 'box', name: 'Box', dns: 'box.ts.net', os: 'linux', url: 'https://box.ts.net:7443',
    deviceType: 'desktop', available: true, canWake: false, viewing: false,
  };
  answer = (seen) => {
    if (seen.path.startsWith('/api/hub/state?since=0')) return { body: '{"version":1,"devices":[],"prompts":[],"services":{}}' };
    if (seen.path.startsWith('/api/nearby')) return { body: JSON.stringify({ devices: [], transfers: [], access: [access] }) };
    if (seen.path === '/api/peers') return { body: JSON.stringify([peer]) };
    if (seen.path === '/api/status') return { body: '{}' };
    return new Promise(() => {});
  };
  const grants: [string, 'open' | 'copy'][] = [];
  const seen: AppState[] = [];
  const follower = followState({
    get: (call, signal) => callHost(call, { ...port(), signal }),
    emit: (state) => seen.push(state),
    system,
    granted: (url, action) => grants.push([url, action]),
  });
  follower.expect(access.id, 'copy');
  while (!grants.length || !seen.at(-1)?.peers.length) await new Promise((done) => { setTimeout(done, 5); });
  follower.refresh();
  await new Promise((done) => { setTimeout(done, 100); });
  follower.stop();
  expect(grants).toEqual([[access.url, 'copy']]);
  expect(seen.at(-1)?.peers).toEqual([peer]);
  expect(JSON.stringify(seen)).not.toContain('copysecret');
});

const MESSAGE = 'ab'.repeat(16);
const JPEG = Uint8Array.of(0xff, 0xd8, 0xff, 0xe0, 1, 2);

test('the calls of a chat', () => {
  const cases: [string, unknown[], string, Record<string, unknown>][] = [
    ['chatOpen', [ID, 200], 'chat/open', { id: ID, limit: 200 }],
    ['chatOpen', ['', undefined], 'chat/open', { id: '' }],
    ['chatSend', [ID, 'x', MESSAGE], 'chat/send', { id: ID, text: 'x', reply: MESSAGE }],
    ['chatFile', [ID, '/a/b.pdf', '', { photo: false }], 'chat/file', { id: ID, path: '/a/b.pdf', text: '', photo: false }],
    ['chatReact', [ID, MESSAGE, ''], 'chat/react', { id: ID, message: MESSAGE, emoji: '' }],
    ['chatRemove', [ID, MESSAGE], 'chat/remove', { id: ID, message: MESSAGE }],
    ['chatFetch', [ID, MESSAGE], 'chat/fetch', { id: ID, message: MESSAGE }],
    ['chatFetchStop', [ID, MESSAGE], 'chat/fetch-stop', { id: ID, message: MESSAGE }],
    ['chatSave', [ID, MESSAGE], 'chat/save', { id: ID, message: MESSAGE }],
    ['chatRecord', [ID, false, true], 'chat/record', { id: ID, on: false, send: true }],
    ['chatPlay', [ID, MESSAGE, true], 'chat/play', { id: ID, message: MESSAGE, on: true }],
    ['chatTalk', [ID, 'off'], 'chat/talk', { id: ID, talk: 'off' }],
    ['walkieDirect', [ID], 'walkie/direct', { id: ID }],
  ];
  for (const [name, values, path, body] of cases) {
    expect(buildCall(name, values), name).toEqual({ path: `/api/hub/${path}`, method: 'POST', body });
  }
  const bad: [string, unknown[]][] = [
    ['chatOpen', [ID, 99]], ['chatOpen', [ID, 1001]], ['chatSend', [ID, 'x', 'no']], ['chatFile', [ID, 'a', '', { photo: false }]],
    ['chatFile', [ID, '/a', 'x'.repeat(1001), { photo: false }]], ['chatFile', [ID, '/a', '', null]], ['chatFile', [ID, '/a', '', {}]],
    ['chatFile', [ID, '/a', '', { photo: true, w: 0 }]], ['chatFile', [ID, '/a', '', { photo: true, thumb: 'iVBORw0K' }]],
    ['chatFile', [ID, '/a', '', { photo: true, thumb: `/9j/${'A'.repeat(16_384)}` }]], ['chatFile', [ID, '/a', '', { photo: true, mime: 'A B' }]],
    ['chatReact', [ID, MESSAGE, '😀'.repeat(9)]], ['chatRemove', [ID, '..']], ['chatRecord', [ID, true]], ['chatTalk', [ID, 'maybe']],
    ['walkieDirect', ['']],
  ];
  for (const [name, values] of bad) expect(() => buildCall(name, values), name).toThrow('Invalid request.');
  expect(() => mediaOf(ID, '../x')).toThrow('Invalid request.');
});

test('media of a chat is a picture of at most 1 MiB or nothing', async () => {
  const ascii = (text: string) => new TextEncoder().encode(text);
  for (const good of [JPEG, PNG, ascii('RIFF0000WEBPVP8 '), ascii('GIF89a..')]) {
    answer = () => ({ type: 'image/jpeg', body: good });
    expect(new Uint8Array(await fetchMedia(mediaOf(ID, MESSAGE), port()))).toEqual(good);
  }
  expect(host.requests[0]!.path).toBe(`/api/hub/chat/media/${ID}/${MESSAGE}`);
  const large = new Uint8Array(1_048_577);
  large.set(JPEG);
  for (const bad of [ascii('<svg/>'), large]) {
    answer = () => ({ type: 'image/jpeg', body: bad });
    expect(await failure(fetchMedia(mediaOf(ID, MESSAGE), port()))).toBeInstanceOf(HostError);
  }
});

test('a photo is a file only while the host takes it', async () => {
  let path = '';
  answer = (seen) => {
    const body = JSON.parse(seen.body);
    path = body.path;
    expect(body).toEqual({ id: ID, path, text: 'hi', photo: true, w: 4, h: 3, mime: 'image/jpeg' });
    expect(new Uint8Array(readFileSync(path))).toEqual(JPEG);
    expect(statSync(path).mode & 0o777).toBe(0o600);
    return { body: '{}' };
  };
  await sendPhoto(host.dir, ID, JPEG, { text: 'hi', w: 4, h: 3 }, port());
  expect(path).toMatch(/\/lightsout-[^/]+\/photo\.jpg$/);
  expect(existsSync(path)).toBe(false);
  answer = () => ({ status: 409, body: '{"error":"No."}' });
  expect((await failure(sendPhoto(host.dir, ID, JPEG, {}, port()))).message).toBe('No.');
  for (const bad of [PNG, new Uint8Array(1_048_577).fill(0xff), 'text']) {
    expect((await failure(sendPhoto(host.dir, ID, bad, {}, port()))).message).toBe('Invalid request.');
  }
  expect(readdirSync(host.dir)).toEqual(['local.key']);
});
