import test from 'node:test';
import assert from 'node:assert/strict';
import { groupByDay, linkParts, unreadTotal, withThreads } from '../desktop/src/shared/hub/chat-model.js';

test('messages are grouped by local day, in the order given', () => {
  const at = (day, hour) => new Date(2026, 0, day, hour).getTime();
  const groups = groupByDay([{ id: 'a', at: at(1, 0) }, { id: 'b', at: at(1, 23) }, { id: 'c', at: at(2, 0) },
    { id: 'd', at: at(1, 12) }]);
  assert.deepEqual(groups.map((g) => g.messages.map((m) => m.id)), [['a', 'b'], ['c'], ['d']]);
  assert.equal(groups[1].at, at(2, 0));
  assert.deepEqual(groupByDay(undefined), []);
});

test('only http and https addresses become links', () => {
  assert.deepEqual(linkParts('see https://a.example/x?q=1. ok'), [
    { text: 'see ' }, { text: 'https://a.example/x?q=1', href: 'https://a.example/x?q=1' }, { text: '. ok' },
  ]);
  const hrefs = (text) => linkParts(text).filter((p) => p.href).map((p) => p.href);
  assert.deepEqual(hrefs('(http://a.example/w_(b)), HTTPS://B.example!'), ['http://a.example/w_(b)', 'HTTPS://B.example']);
  assert.deepEqual(hrefs('javascript:alert(1) data:text/html,x ftp://a file:///etc/passwd www.a.example http://'), []);
  assert.deepEqual(hrefs('http://a.example/<script> http://b.example"x http://c.example\u202Egpj'),
    ['http://a.example/', 'http://b.example', 'http://c.example']);
});

test('the parts give back the whole text', () => {
  for (const text of ['', 'a\nb', 'http://', 'x https://a.example, y http://b.example', '<img src=x>']) {
    assert.equal(linkParts(text).map((p) => p.text).join(''), text);
  }
});

test('unread counts leave out blocked threads', () => {
  assert.equal(unreadTotal([{ unread: 2 }, { unread: 3, blocked: true }, { unread: 0 }, { unread: 1 }]), 3);
  assert.equal(unreadTotal(undefined), 0);
});

test('a thread of a device that is gone stays in the list', () => {
  const list = withThreads([{ id: '1' }], [{ id: '1', name: 'A' }, { id: '2', name: 'B' }]);
  assert.deepEqual(list, [{ id: '1' }, { id: '2', name: 'B', relation: 'stranger', online: false }]);
  assert.deepEqual(withThreads(undefined, undefined), []);
});

test('the fields of a conversation pass through the list', () => {
  const thread = { id: 'p', name: 'Lea', unread: 2, blocked: false, talk: 'ask', online: true, devices: ['d'], v2: true, last: null };
  assert.deepEqual(withThreads([thread], [{ id: 'p', name: 'Lea' }]), [thread]);
  assert.equal(unreadTotal([thread]), 2);
});
