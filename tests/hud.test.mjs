import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import { hudState } from '../web/overlay.js';

test('HUD on shows the HUD and hides the dock pill', () => {
  assert.deepEqual(hudState(true), { showHud: true, showPill: false });
});

test('HUD off shows the dock pill and hides the HUD', () => {
  assert.deepEqual(hudState(false), { showHud: false, showPill: true });
});

test('pill and HUD are never both shown', () => {
  for (const on of [true, false]) {
    const { showHud, showPill } = hudState(on);
    assert.notEqual(showHud, showPill);
  }
  const css = fs.readFileSync(new URL('../web/dock.css', import.meta.url), 'utf8');
  assert.match(css, /#viewer\.hud-on \.toolbarStats,\s*#viewer\.hud-on \.revealStats \{\s*display: none/);
});

test('the collapsed dock keeps a visible grip while the HUD is on', () => {
  const css = fs.readFileSync(new URL('../web/dock.css', import.meta.url), 'utf8');
  assert.match(css, /#viewer\.hud-on #revealBar::before \{[^}]*width: \d+px;[^}]*background:/);
});

test('two-column landscape rules need real width, so a WebView with no height stays in one column', () => {
  const css = fs.readFileSync(new URL('../web/surfaces.css', import.meta.url), 'utf8');
  const rules = css.match(/@media \(orientation: landscape\)[^{]*/g);
  assert.ok(rules.length > 0);
  for (const rule of rules) assert.match(rule, /min-width: 560px/);
});
