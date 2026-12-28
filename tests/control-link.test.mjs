import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import * as wire from '../desktop/src/shared/hub/remote-wire.js';

// The vendored library finds WebCrypto through `self`, which a browser has and Node 20 has not.
globalThis.self ??= globalThis;
const link = await import('../site/r/link.js');
const { openRelays } = await import('../site/r/relay.js');
const input = await import('../site/r/input.js');

const read = (path) => readFileSync(new URL('../' + path, import.meta.url), 'utf8');
const fixture = JSON.parse(read('tests/fixtures/control-link.json'));
const { unhex, hex } = link;
const phone = unhex(fixture.phone.public);
const page = unhex(fixture.page.public);
const e = unhex(fixture.e);
const bytes = (text) => Uint8Array.from(Buffer.from(text, 'base64'));
const [hello, wait] = fixture.messages;

test('a link gives its 64 digits, a cut one nothing', () => {
  assert.equal(link.parseLink(new URL(fixture.link).hash), fixture.s);
  for (const bad of ['', '#', '#1', `#1${fixture.s.slice(1)}`, `#2${fixture.s}`, `#1${fixture.s}0`, `#1${fixture.s.toUpperCase()}`]) {
    assert.equal(link.parseLink(bad), null, bad);
  }
});

test('the keys are those of lo_find_keys', async () => {
  for (const side of [fixture.phone, fixture.page]) {
    const keys = await link.findKeys(fixture.s, side.code);
    assert.equal(hex(keys.f), side.f);
    assert.equal(hex(keys.secret), side.secret);
    assert.equal(hex(keys.publicKey), side.public);
  }
  assert.equal(hex(await link.linkKey(unhex(fixture.phone.f))), fixture.e);
});

test('one sealed message each way; a wrong key, sender or byte opens nothing', async () => {
  for (const m of fixture.messages) {
    assert.equal(Buffer.from(await link.seal(e, m.plain, m.from, unhex(m.iv))).toString('base64'), m.content);
    assert.equal(await link.open(e, bytes(m.content), m.from), m.plain);
    assert.equal(await link.open(e, bytes(m.content), m.from === 'page' ? 'phone' : 'page'), null);
    assert.equal(await link.open(unhex(fixture.phone.f), bytes(m.content), m.from), null);
    const forged = bytes(m.content);
    forged[20] ^= 1;
    assert.equal(await link.open(e, forged, m.from), null);
  }
  assert.equal(await link.open(e, new Uint8Array(20), 'phone'), null);
});

test('an event is signed with a fresh key; a foreign or forged one is not read', async () => {
  const first = await link.event(phone, bytes(hello.content), 1800000000);
  const second = await link.event(phone, bytes(hello.content), 1800000000);
  assert.notEqual(first.pubkey, second.pubkey);
  assert.equal(first.kind, 20445);
  assert.deepEqual(first.tags, [['p', fixture.phone.public]]);
  assert.equal(Buffer.from(await link.readEvent(first, phone)).toString('base64'), hello.content);
  assert.equal(await link.readEvent(first, page), null, 'for somebody else');
  assert.equal(await link.readEvent({ ...first, content: wait.content }, phone), null, 'changed content');
  assert.equal(await link.readEvent({ ...first, sig: second.sig }, phone), null, 'another signature');
  assert.equal(await link.readEvent({ ...first, kind: 4455 }, phone), null);
  assert.equal(await link.readEvent(null, phone), null);
});

test('a visit takes each n once, nothing old, nothing of another visit', () => {
  let now = 1800000000;
  const session = new link.Session({ id: '0011223344556677', now: () => now });
  assert.deepEqual(session.wrap({ t: 'hello' }), { t: 'hello', s: session.id, n: 1, at: now });
  assert.equal(session.wrap({ t: 'bye' }).n, 2);
  assert.equal(session.state, 'connecting');
  assert.equal(session.take(wait.plain).t, 'wait');
  assert.equal(session.state, 'waiting');
  assert.equal(session.take(wait.plain), null, 'reused n');
  const message = (more) => JSON.stringify({ t: 'ice', s: session.id, n: 2, at: now, ...more });
  assert.equal(session.take(message({ at: now - 91 })), null, 'older than 90 s');
  assert.equal(session.take(message({ s: 'ffffffffffffffff' })), null, 'another visit');
  assert.equal(session.take(message({ n: 0 })), null);
  assert.equal(session.take('not JSON'), null);
  assert.equal(session.take(null), null);
  now += 90;
  assert.equal(session.take(message({ at: now - 90 })).t, 'ice');
  session.live();
  assert.equal(session.state, 'live');
  session.take(message({ t: 'no', why: 'busy', n: 3 }));
  assert.deepEqual([session.state, session.reason], ['ended', 'busy']);
  assert.equal(session.take(message({ n: 4 })), null);
  session.live();
  assert.equal(session.state, 'ended');
});

test('relays: subscribe, give each event once, come back after 2, 4 and 8 s', async () => {
  const sockets = [];
  const timers = [];
  class Socket {
    constructor(url) { Object.assign(this, { url, sent: [], readyState: 0 }); sockets.push(this); }
    send(text) { this.sent.push(JSON.parse(text)); }
    close() { this.readyState = 3; this.onclose?.(); }
    open() { this.readyState = 1; this.onopen(); }
  }
  const got = [];
  const relays = openRelays({
    urls: link.RELAYS, own: fixture.page.public, Socket, now: () => 1800000000,
    setTimer: (fn, ms) => timers.push({ fn, ms }), clearTimer: () => {},
    read: (ev) => link.readEvent(ev, page), deliver: (content) => got.push(content),
  });
  assert.equal(sockets.length, 4);
  sockets.forEach((s) => s.open());
  assert.deepEqual(sockets[0].sent[0], ['REQ', 'link', { kinds: [20445], '#p': [fixture.page.public], since: 1800000000 - 90 }]);

  const event = await link.event(page, bytes(wait.content), 1800000000);
  const foreign = await link.event(phone, bytes(wait.content), 1800000000);
  const give = (socket, ev) => socket.onmessage({ data: JSON.stringify(['EVENT', 'link', ev]) });
  give(sockets[0], { ...event, content: hello.content }); // a forged copy first
  give(sockets[0], foreign);
  give(sockets[1], event);
  give(sockets[2], event);
  sockets[3].onmessage({ data: 'nonsense' });
  await new Promise((done) => setTimeout(done, 300));
  assert.equal(got.length, 1);

  relays.publish(event);
  assert.deepEqual(sockets[1].sent.at(-1), ['EVENT', event]);

  let socket = sockets[0];
  for (const expected of [2000, 4000, 8000, 8000]) {
    socket.close();
    assert.equal(timers.at(-1).ms, expected);
    timers.at(-1).fn();
    socket = sockets.at(-1);
  }
  const count = timers.length;
  relays.close();
  assert.equal(timers.length, count, 'nothing comes back after close');
});

test('the packets are those of the desktop app', () => {
  assert.deepEqual(input.actionPacket(6, true), wire.action(6, true));
  assert.deepEqual(input.pointPacket(1, 65535, 7), wire.pointPacket(1, 65535, 7));
  assert.deepEqual(input.scrollPacket(-40000, 12.4), wire.scroll(-40000, 12.4));
  assert.deepEqual(input.keyPacket(true, 1, 'Backspace'), wire.key(true, 1, 'Backspace'));
  assert.equal(input.keyPacket(true, 0, 'no key'), null);
  const long = 'é'.repeat(1500) + '\0a';
  assert.deepEqual(input.textPackets(long), wire.text(long));
  for (const name of ['action', 'scroll', 'text', 'key', 'point']) assert.equal(input.KIND[name], wire.KIND[name]);
});

test('a place on the contained picture, and what a text field changed', () => {
  const box = { width: 200, height: 200 };
  const picture = { width: 100, height: 200 };
  assert.deepEqual(input.pictureAt(box, picture, 50, 0), { x: 0, y: 0 });
  assert.deepEqual(input.pictureAt(box, picture, 150, 200), { x: 65535, y: 65535 });
  assert.equal(input.pictureAt(box, picture, 49, 10), null);
  assert.deepEqual(input.typed(' ', ' a'), { back: 0, add: 'a' });
  assert.deepEqual(input.typed(' teh', ' the '), { back: 2, add: 'he ' });
  assert.deepEqual(input.typed(' 😀', ''), { back: 2, add: '' });
});

test('a held finger is repeated every 250 ms, moves go at most 60 a second', () => {
  let clock = 0;
  const timers = new Map();
  let id = 0;
  const sent = [];
  const finger = input.createInput({
    send: (p) => sent.push(p), now: () => clock,
    setTimer: (fn, ms) => { timers.set(++id, { fn, at: clock + ms }); return id; },
    clearTimer: (i) => timers.delete(i),
  });
  const run = (until) => {
    for (;;) {
      const next = [...timers].sort((a, b) => a[1].at - b[1].at)[0];
      if (!next || next[1].at > until) break;
      timers.delete(next[0]);
      clock = next[1].at;
      next[1].fn();
    }
    clock = until;
  };
  finger.down({ x: 1, y: 2 });
  run(600);
  assert.deepEqual(sent, [1, 1, 1].map((phase) => input.pointPacket(phase, 1, 2)));

  sent.length = 0;
  for (let i = 0; i < 100; i += 1) {
    finger.move({ x: i, y: i });
    run(clock + 1);
  }
  const moves = sent.filter((p) => p[1] === 0);
  assert.ok(moves.length >= 5 && moves.length <= 7, `${moves.length} moves in 100 ms`);

  finger.move({ x: 500, y: 500 });
  finger.up();
  assert.deepEqual(sent.slice(-2), [input.pointPacket(0, 500, 500), input.pointPacket(2, 500, 500)]);
  sent.length = 0;
  run(clock + 2000);
  assert.deepEqual(sent, [], 'nothing after the finger left');
});

test('the page takes no foreign file, stores nothing and says what R15 asks', () => {
  const html = read('site/r/index.html');
  assert.ok(html.includes("default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; media-src blob:; connect-src wss:; base-uri 'none'; form-action 'none'"));
  assert.ok(html.includes('content="no-referrer"') && html.includes('content="noindex"'));
  assert.doesNotMatch(html, /(src|href)="(https?:)?\/\/|<style|<script(?![^>]*src=)| style=/);
  const code = ['main.js', 'link.js', 'relay.js', 'input.js'].map((name) => read(`site/r/${name}`)).join('\n');
  assert.doesNotMatch(code, /localStorage|sessionStorage|indexedDB|document\.cookie|innerHTML|fetch\(/);
  assert.ok(code.includes('history.replaceState'));
  for (const words of ['Connecting…', 'Waiting for a yes on the phone…', 'The phone is locked.', 'Not allowed.',
    'Somebody else is connected.', 'This link no longer works. Ask for a new one.', 'No direct way to this phone.',
    'This browser cannot do this.']) assert.ok((code + html).includes(words), words);
});
