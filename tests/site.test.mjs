import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL('../' + path, import.meta.url), 'utf8');
const site = read('site/index.html');
const catalog = read('icm/docs/features.md');
const coverage = JSON.parse(read('icm/docs/site-coverage.json'));
const version = read('linux/CMakeLists.txt').match(/set\(GHOSTDESK_VERSION "([^"]+)"\)/)[1];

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

test('the site is on the current version', () => {
  const shown = [...site.matchAll(/(?:\bv|_|-)(\d+\.\d+\.\d+)/g)].map((match) => match[1]);
  // Font Awesome's CDN path is the only other version on the page.
  const stale = shown.filter((found) => found !== version && found !== '6.5.2');
  assert.deepEqual(stale, [], `site/index.html still names an older release; expected ${version}`);
  const next = site.match(/id="next" data-after="([^"]+)"/);
  if (next) assert.equal(next[1], version, 'move "Coming in the next release" into "What\'s new" and remove it');
});
