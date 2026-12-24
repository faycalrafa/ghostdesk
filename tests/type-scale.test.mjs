import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';

const web = new URL('../web/', import.meta.url);

test('stylesheets take every font size from the type scale in tokens.css', () => {
  const files = fs.readdirSync(web).filter((name) => name.endsWith('.css') && name !== 'tokens.css');
  assert.ok(files.includes('style.css'));
  for (const name of files) {
    const css = fs.readFileSync(new URL(name, web), 'utf8').replace(/\/\*[\s\S]*?\*\//g, '');
    for (const [, property, value] of css.matchAll(/(?<![\w-])(font|font-size)\s*:\s*([^;}]+)/g)) {
      const ok = value.trim() === 'inherit' || /^var\(--text-(sm|md|lg)\)(\/|\s*(!important)?$)/.test(value.trim());
      assert.ok(ok, `${name}: ${property}: ${value.trim()}`);
    }
  }
});

test('stylesheets space with tokens: a px literal in padding, margin or gap is marked optical', () => {
  for (const name of fs.readdirSync(web).filter((n) => n.endsWith('.css'))) {
    const css = fs.readFileSync(new URL(name, web), 'utf8');
    // Comments are blanked, not removed, so offsets still match the source.
    const code = css.replace(/\/\*[\s\S]*?\*\//g, (c) => c.replace(/[^\n]/g, ' '));
    const spacing = /(?<![\w-])((?:padding|margin)(?:-[a-z]+)*|(?:row-|column-)?gap)\s*:\s*([^;{}]+)/g;
    for (const match of code.matchAll(spacing)) {
      if (!/(?<![\w.])(?!0px)\d*\.?\d+px/.test(match[2])) continue;
      const end = css.indexOf('\n', match.index + match[0].length);
      const lines = css.slice(match.index, end < 0 ? css.length : end);
      assert.ok(lines.includes('/* optical */'), `${name}: ${match[1]}: ${match[2].trim()}`);
    }
  }
});
