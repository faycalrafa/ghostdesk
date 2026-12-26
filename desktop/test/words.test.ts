import { expect, test } from 'bun:test';
import { readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';

import { DESK, t } from '../src/ui/i18n.ts';

const root = join(import.meta.dirname, '../src/ui');
const english = DESK.en!;
const holes = (text: string) => (text.match(/\{\w+\}/g) ?? []).sort();

test('nine languages have the same words with the same names in them', () => {
  expect(Object.keys(DESK)).toHaveLength(9);
  for (const [lang, words] of Object.entries(DESK)) {
    expect(Object.keys(words).sort(), lang).toEqual(Object.keys(english).sort());
    for (const [key, text] of Object.entries(words)) {
      expect(holes(text), `${lang} ${key}`).toEqual(holes(english[key]!));
      expect(text.trim().length, `${lang} ${key}`).toBeGreaterThan(0);
    }
  }
});

test('every word that a page names exists, and none is left over', () => {
  const source = readdirSync(root, { recursive: true, encoding: 'utf8' }).filter((name) => /\.tsx?$/.test(name))
    .map((name) => readFileSync(join(root, name), 'utf8')).join('\n');
  const named = [...source.matchAll(/'((?:desk|hub|gp|conn|toast)\.[\w.]+)'/g)].map((match) => match[1]!);
  expect(named.length).toBeGreaterThan(200);
  for (const key of named) expect(t(key) === key, key).toBe(false);
  const built = [...source.matchAll(/`(desk\.[\w.]*)\$\{/g)].map((match) => match[1]!);
  for (const key of Object.keys(english)) expect(named.includes(key) || built.some((start) => key.startsWith(start)), key).toBe(true);
});

test('names are put into a sentence', () => {
  expect(t('desk.askControl', { name: '{name} $&' })).toBe('{name} $& wants to control this computer');
});
