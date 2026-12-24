import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL('../' + path, import.meta.url), 'utf8');
const site = read('site/index.html');
const catalog = read('icm/docs/features.md');
const coverage = JSON.parse(read('icm/docs/site-coverage.json'));
const version = read('VERSION').trim();

const features = catalog.split('\n')
  .map((line) => line.split('|').map((cell) => cell.trim()))
  .filter((cells) => cells.length >= 7 && /^`\w+`$/.test(cells[5]))
  .map((cells) => cells[1]);

test('every catalogued feature has a decision about the site', () => {
  assert.ok(features.length > 0);
  assert.deepEqual(Object.keys(coverage).sort(), [...features].sort(),
    'icm/docs/site-coverage.json must list exactly the features in icm/docs/features.md');
  for (const [name, entry] of Object.entries(coverage)) {
    if (entry.site) assert.ok(site.includes(`data-feature="${entry.site}"`), `${name}: no data-feature="${entry.site}" on the site`);
    else assert.ok(entry.hidden, `${name}: give a site id or a reason in "hidden"`);
  }
});

test('the site names one version: the last release until the next one ships', () => {
  const releasing = process.env.GHOSTDESK_RELEASE_VERSION;
  const next = site.match(/id="next" data-after="([^"]+)"/);
  if (releasing) {
    assert.equal(version, releasing, 'VERSION must match the release');
    assert.ok(!next, 'move "Coming in the next release" into "What\'s new" and remove it');
  }
  // Unreleased work keeps the page on the last release, so its download links work.
  const expected = next ? next[1] : version;
  const shown = [...site.matchAll(/(?:\bv|_|-)(\d+\.\d+\.\d+)/g)].map((match) => match[1]);
  // Font Awesome's CDN path is the only other version on the page.
  const wrong = shown.filter((found) => found !== expected && found !== '6.5.2');
  assert.deepEqual(wrong, [], `site/index.html should only name ${expected}`);
});
