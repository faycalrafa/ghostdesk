import test from 'node:test';
import assert from 'node:assert/strict';
import { bridgeState, createPadSender, mountPad } from '../web/pad/pad.js';

/* Just enough DOM to mount the controller page and touch it. */
class Element {
  constructor(tag = 'div') {
    Object.assign(this, { tag, children: [], dataset: {}, style: {}, hidden: false, clientWidth: 800, clientHeight: 320 });
    this.attrs = {};
    this.listeners = {};
    this.classes = new Set();
    this.classList = {
      add: (name) => this.classes.add(name),
      remove: (name) => this.classes.delete(name),
      toggle: (name, on) => (on ? this.classes.add(name) : this.classes.delete(name)),
    };
  }
  set className(value) { for (const name of value.split(' ')) this.classes.add(name); }
  set innerHTML(_) { this.children = [new Element('span'), new Element('span')]; }
  get firstChild() { return this.children[0]; }
  get lastChild() { return this.children.at(-1); }
  setAttribute(name, value) { this.attrs[name] = String(value); }
  getAttribute(name) { return this.attrs[name] ?? null; }
  append(...nodes) { this.children.push(...nodes); }
  after() {}
  before() {}
  remove() {}
  replaceChildren(...nodes) { this.children = nodes; }
  addEventListener(type, run) { (this.listeners[type] ??= []).push(run); }
  removeEventListener() {}
  getBoundingClientRect() { return { left: 0, top: 0, width: 100, height: 100 }; }
  setPointerCapture() {}
  releasePointerCapture() {}
  contains(node) { return node === this || this.children.some((child) => child.contains(node)); }
  querySelectorAll() { return []; }
  focus() { document.activeElement = this; }
  all() { return [this, ...this.children.flatMap((child) => child.all())]; }
  fire(type, event = {}) {
    for (const run of this.listeners[type] ?? []) {
      run({ pointerId: 1, clientX: 50, clientY: 50, preventDefault() {}, stopPropagation() {}, target: this, ...event });
    }
  }
}

function mount({ preset, store = {} } = {}) {
  const body = new Element();
  globalThis.document = Object.assign(new Element(), {
    body, createElement: (tag) => new Element(tag), getElementById: () => null, documentElement: new Element(),
  });
  globalThis.window = Object.assign(new Element(), {});
  globalThis.history = { state: null, pushState() {}, back() {} };
  globalThis.localStorage = {
    getItem: (key) => store[key] ?? null, setItem: (key, value) => { store[key] = value; }, removeItem: (key) => { delete store[key]; },
  };
  const log = [];
  const layer = new Element();
  const bar = new Element();
  const bridge = {
    pad: (json, type) => log.push(['pad', JSON.parse(json).buttons, type]),
    key: (...args) => log.push(['key', ...args]),
    mouse: (...args) => log.push(['mouse', ...args]),
    vibrate() {},
    preset: (name) => log.push(['preset', name]),
    close: () => log.push(['close']),
  };
  const pad = mountPad({ layer, bar, bridge, preset });
  assert.deepEqual(log.splice(0), [['preset', store['ghostdesk.gamepad.preset'] ?? preset ?? 'xbox']]);
  const control = (id) => layer.all().find((node) => node.dataset.id === id);
  const named = (name) => bar.all().find((node) => node.attrs['aria-label'] === name);
  const choose = (name) => {
    bar.all().find((node) => node.attrs['aria-haspopup']).onclick({});
    bar.all().find((node) => node.dataset.preset === name).onclick({});
  };
  return { pad, layer, log, store, control, named, choose };
}

test('a press sends its button and a release sends none', () => {
  const { log, control } = mount();
  control('south').fire('pointerdown');
  control('south').fire('pointerup');
  assert.deepEqual(log, [['pad', 1, 1], ['pad', 0, 1]]);
});

test('Generic sends keys and mouse buttons', () => {
  const { log, control } = mount({ preset: 'generic' });
  control('south').fire('pointerdown');
  control('south').fire('pointerup');
  control('west').fire('pointerdown');
  control('west').fire('pointerup');
  assert.deepEqual(log, [['key', 'Space', true], ['key', 'Space', false], ['mouse', 0, true], ['mouse', 0, false]]);
});

test('another preset lets go of everything first and is remembered', () => {
  const { log, control, choose, store } = mount();
  control('east').fire('pointerdown');
  choose('playstation');
  assert.deepEqual(log, [['pad', 2, 1], ['pad', 0, 1], ['preset', 'playstation']]);
  assert.equal(store['ghostdesk.gamepad.preset'], 'playstation');
  log.length = 0;
  control('east').fire('pointerdown');
  assert.deepEqual(log, [['pad', 2, 2]]);
  mount({ preset: 'xbox', store }); // the choice made here wins
});

test('Guide holds its bit together with the other buttons', () => {
  const { log, control, named } = mount();
  named('Guide').fire('pointerdown');
  control('south').fire('pointerdown');
  named('Guide').fire('pointerup');
  assert.deepEqual(log, [['pad', 256, 1], ['pad', 257, 1], ['pad', 1, 1]]);
});

test('Back closes what is open and nothing else', () => {
  const { pad, named } = mount();
  assert.equal(pad.back(), false);
  named('Controller type: Xbox').onclick({});
  assert.equal(pad.back(), true);
  assert.equal(pad.back(), false);
});

test('leaving the page lets go; a real controller takes the place of the one on the screen', () => {
  const { pad, layer, log, control, named } = mount();
  control('south').fire('pointerdown');
  window.fire('blur');
  assert.deepEqual(log.splice(0), [['pad', 1, 1], ['pad', 0, 1]]);
  pad.setPhysical(true);
  assert.equal(layer.hidden, true);
  assert.equal(named('Guide').hidden, true);
  window.fire('blur');
  assert.deepEqual(log, []);
  pad.setPhysical(false);
  assert.equal(layer.hidden, false);
  assert.ok(control('south'));
});

test('sticks are -1..1 and triggers 0..1', () => {
  assert.deepEqual(
    bridgeState({ held: new Set(['r2', 'l1']), left: { x: -1, y: 0.5 }, right: { x: 0, y: 1 } }),
    { buttons: 16, lx: -1, ly: 0.5, rx: 0, ry: 1, lt: 0, rt: 1 },
  );
});

test('stick movement is held back for 8 ms, a button is not, and the newest state arrives', () => {
  const sent = [];
  let time = 100;
  let timer = null;
  const send = createPadSender((text) => sent.push(JSON.parse(text)), {
    now: () => time, setTimer: (run) => { timer = run; return 1; }, clearTimer: () => { timer = null; },
  });
  const state = (lx, buttons = 0) => ({ buttons, lx, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 });
  send(state(0.1));
  send(state(0.2));
  send(state(0.3));
  assert.deepEqual(sent.map((s) => s.lx), [0.1]);
  time = 108;
  timer();
  assert.deepEqual(sent.map((s) => s.lx), [0.1, 0.3]);
  send(state(0.4, 1));
  send(state(0.4, 0));
  assert.deepEqual(sent.slice(2).map((s) => s.buttons), [1, 0]);
});
