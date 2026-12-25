import test from 'node:test';
import assert from 'node:assert/strict';
import { GHOST_MOODS, ghostSvg } from '../web/ghost.js';

const withoutIds = (markup) => markup.replace(/gdg\d+-/g, 'gdg-');

function assertWellFormed(markup) {
  const open = [];
  const rest = markup.replace(/<(\/?)([a-zA-Z]+)((?:\s+[\w:-]+="[^"<>]*")*)\s*(\/?)>/g, (_, closing, tag, _attrs, empty) => {
    if (closing) assert.equal(open.pop(), tag);
    else if (!empty) open.push(tag);
    return '';
  });
  assert.doesNotMatch(rest, /[<>]|undefined|NaN/);
  assert.deepEqual(open, []);
}

test('the 17 moods are well-formed markup without script', () => {
  assert.equal(GHOST_MOODS.length, 17);
  assert.equal(new Set(GHOST_MOODS).size, 17);
  for (const mood of GHOST_MOODS) {
    assert.equal(mood, mood.toLowerCase());
    const markup = ghostSvg(mood);
    assert.ok(markup.startsWith('<svg'), mood);
    assert.doesNotMatch(markup, /<script|RING/);
    assertWellFormed(markup);
  }
});

test('an unknown mood draws calm', () => {
  assert.equal(withoutIds(ghostSvg('nope')), withoutIds(ghostSvg('calm')));
});

test('two ghosts do not share gradient ids', () => {
  const ids = (markup) => [...markup.matchAll(/ id="([^"]+)"/g)].map((match) => match[1]);
  const [first, second] = [ids(ghostSvg('working')), ids(ghostSvg('working'))];
  assert.ok(first.length);
  assert.ok(first.every((id) => !second.includes(id)));
});
