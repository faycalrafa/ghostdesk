import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import { START, TABS, moved } from '../src/ui/nav.ts';
import { Rail } from '../src/ui/shell/Rail.tsx';

import { ALT, CTRL, META, SHIFT, createPresser, modsOf, shortcut, stateOf, tapped, used } from '../src/ui/remote/keysModel.ts';
import type { Sticky } from '../src/ui/remote/keysModel.ts';
import { controllerState, wireState } from '../src/ui/remote/Pad.tsx';
import { remoteNote } from '../src/ui/remote/RemotePage.tsx';

const NONE: Sticky = {};
const all = (...mods: number[]) => mods.reduce(tapped, NONE);

// The first six are those of StickyKeysTest.kt.
test('a tap goes through three states', () => {
  let keys = NONE;
  expect(stateOf(keys, CTRL)).toBe('off');
  for (const state of ['once', 'locked', 'off', 'once']) {
    keys = tapped(keys, CTRL);
    expect(stateOf(keys, CTRL)).toBe(state);
  }
});

test('a key uses up what is held once and keeps what is locked', () => {
  const keys = used(all(CTRL, ALT, ALT));
  expect([stateOf(keys, CTRL), stateOf(keys, ALT), modsOf(keys)]).toEqual(['off', 'locked', ALT]);
});

test('modifiers add up', () => {
  expect([modsOf(NONE), modsOf(all(CTRL, SHIFT)), modsOf(all(CTRL, SHIFT, META))]).toEqual([0, CTRL | SHIFT, CTRL | SHIFT | META]);
});

test('a letter with a modifier is a key and everything else is text', () => {
  expect(shortcut('c', CTRL)).toEqual(['KeyC', 2]);
  expect(shortcut('C', CTRL)).toEqual(['KeyC', CTRL | SHIFT]);
  expect(shortcut('0', ALT)).toEqual(['Digit0', ALT]);
  expect(shortcut('\n', META)).toEqual(['Enter', META]);
  for (const [text, mods] of [['é', CTRL], ['cd', CTRL], ['', CTRL], ['c', 0], ['c', SHIFT], ['😀', CTRL]] as const) {
    expect(shortcut(text, mods), `${text} ${mods}`).toBeNull();
  }
});

function presser() {
  const log: string[] = [];
  const timers: { fn: () => void; ms: number }[] = [];
  let keys = NONE;
  const keyboard = createPresser({
    key: (code, mods, down) => log.push(`${code} ${mods} ${down}`), mods: () => modsOf(keys), used: () => { keys = used(keys); },
    setTimer: (fn, ms) => timers.push({ fn, ms }), clearTimer: (timer) => { if (timer) timers.length = 0; },
  });
  return { log, timers, keyboard, tap: (mod: number) => { keys = tapped(keys, mod); }, mods: () => modsOf(keys) };
}

test('a key keeps its modifiers until it is let go', () => {
  const { log, keyboard, tap, mods } = presser();
  tap(CTRL);
  keyboard.press({ code: 'Escape', label: 'Esc' });
  tap(ALT);
  keyboard.release('Escape');
  expect(log).toEqual(['Escape 2 true', 'Escape 2 false']);
  expect(mods()).toBe(0);
});

test('arrows repeat and the rest do not', () => {
  const { log, timers, keyboard } = presser();
  keyboard.press({ code: 'Tab', label: 'Tab' });
  expect(timers).toHaveLength(0);
  keyboard.press({ code: 'ArrowUp', label: '↑', repeats: true });
  log.length = 0;
  timers[0]!.fn();
  expect(log).toEqual(['ArrowUp 0 false', 'ArrowUp 0 true']);
  expect(timers.map((timer) => timer.ms)).toEqual([400, 80]);
  keyboard.releaseAll();
  expect(timers).toHaveLength(0);
  expect(log.slice(2)).toEqual(['Tab 0 false', 'ArrowUp 0 false']);
});

test('a controller comes in the units of the wire', () => {
  expect(wireState('{"buttons":1,"lx":-1,"ly":0,"rx":0.5,"ry":0,"lt":1,"rt":0}')).toEqual({ buttons: 1, lx: -32767, ly: 0, rx: 16384, ry: 0, lt: 255, rt: 0 });
  const buttons = Array.from({ length: 17 }, (_, i) => ({ pressed: i === 9, touched: false, value: i === 7 ? 0.4 : 0 }));
  const state = controllerState({ buttons, axes: [0.05, 1, 0, 0] });
  expect([state.buttons, state.lx, state.ly, state.rt]).toEqual([1 << 7, 0, 1, 0.4]);
});

test('what the other device needs is said', () => {
  const session = { id: '', state: 'open', why: '', text: true, pointer: true, nav: true, gamepad: true, need: 'accessibility', untyped: 0 } as const;
  expect(remoteNote(session, 'Pixel 8')).toBe('Turn on the Lightsout accessibility service on Pixel 8.');
  expect(remoteNote({ ...session, need: '', untyped: 3 }, 'X1')).toContain('3');
  expect(remoteNote({ ...session, need: '' }, 'X1')).toBe('');
});

test('four parts, the chats first, on Ctrl+1 to Ctrl+4', () => {
  expect(TABS).toEqual(['chats', 'devices', 'folders', 'settings']);
  expect([START.tab, START.channels]).toEqual(['chats', false]);
  const rail = renderToStaticMarkup(<Rail unread={0} onAir update={false} />);
  expect([...rail.matchAll(/data-tab="(\w+)"[^>]*aria-keyshortcuts="Control\+(\d)"/g)].map((found) => `${found[1]} ${found[2]}`)).toEqual(['chats 1', 'devices 2', 'folders 3', 'settings 4']);
  expect(rail).toMatch(/data-tab="chats".*?railDot/);
});

test('the former walkie-talkie place is the channels of the chats, and a chat leaves them', () => {
  const old = moved(START, { tab: 'walkie' as never });
  expect([old.tab, old.channels]).toEqual(['chats', true]);
  expect(moved(old, { tab: 'devices' }).channels).toBe(true);
  expect(moved(old, { chat: 'x' }).channels).toBe(false);
});
