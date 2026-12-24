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
