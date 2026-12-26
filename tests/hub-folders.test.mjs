import test from 'node:test';
import assert from 'node:assert/strict';
import {
  allowedActions, crumbs, formatSize, joinPath, needsSecondTick, pickResult, shareName, sortEntries, validName,
} from '../desktop/src/shared/hub/folders-model.js';

test('folders come first, then names; the list of the host stays as it was', () => {
  const list = [{ name: 'b10', dir: false }, { name: 'z', dir: true }, { name: 'b9', dir: false }, { name: 'A', dir: true }];
  assert.deepEqual(sortEntries(list).map((e) => e.name), ['A', 'z', 'b9', 'b10']);
  assert.equal(list[0].name, 'b10');
  assert.deepEqual(sortEntries(undefined), []);
});

test('paths', () => {
  assert.equal(joinPath('', 'a'), 'a');
  assert.equal(joinPath('a/b', 'c'), 'a/b/c');
  assert.deepEqual(crumbs(''), []);
  assert.deepEqual(crumbs('a/b'), [{ name: 'a', path: 'a' }, { name: 'b', path: 'a/b' }]);
});

test('each level allows its actions and no more', () => {
  const on = (level) => Object.entries(allowedActions(level)).filter(([, v]) => v).map(([k]) => k);
  assert.deepEqual(on('read'), ['download']);
  assert.deepEqual(on('add'), ['download', 'upload', 'mkdir']);
  assert.deepEqual(on('full'), ['download', 'upload', 'mkdir', 'rename', 'delete']);
  assert.deepEqual(on(undefined), []);
  assert.deepEqual(on('root'), []);
});

test('a second tick for a folder or more than one file', () => {
  assert.equal(needsSecondTick([{ dir: false }]), false);
  assert.equal(needsSecondTick([{ dir: true }]), true);
  assert.equal(needsSecondTick([{ dir: false }, { dir: false }]), true);
});

test('names', () => {
  assert.ok(validName('photo 1.jpg'));
  for (const bad of ['', '.', '..', 'a/b', 'a\nb']) assert.equal(validName(bad), false, JSON.stringify(bad));
  assert.equal(shareName('/home/x/Music'), 'Music');
  assert.equal([...shareName(`/a/${'é'.repeat(80)}`)].length, 48);
});

test('only the answer of the own chooser counts', () => {
  assert.equal(pickResult({ n: 2, state: 'open' }, 2), null);
  assert.equal(pickResult({ n: 1, state: 'done', files: ['/old'] }, 2), null);
  assert.deepEqual(pickResult({ n: 2, state: 'done', path: '', files: ['/a'] }, 2), { path: '', files: ['/a'] });
  assert.deepEqual(pickResult({ n: 2, state: 'idle', path: '/x', files: [] }, 2), { path: '', files: [] });
});

test('sizes', () => {
  assert.equal(formatSize(512), '512 byte');
  assert.equal(formatSize(1500), '1.5 kB');
  assert.equal(formatSize(25_000_000), '25 MB');
});
