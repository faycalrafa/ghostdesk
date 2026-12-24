import test from 'node:test';
import assert from 'node:assert/strict';
import {
  COMPONENTS,
  DEFAULT_MAPPING,
  MAPPABLE_CODES,
  PRESETS,
  componentRect,
  defaultLayout,
  loadLayout,
  loadMapping,
  resetLayout,
  resetMapping,
  saveLayout,
  saveMapping,
  stickDirections,
} from '../web/gamepad-model.js';
import {
  createGamepadSender,
  encodeConnect,
  encodeDisconnect,
  encodeState,
} from '../web/gamepad-wire.js';

function fakeStorage(initial = {}) {
  const data = new Map(Object.entries(initial));
  globalThis.localStorage = {
    getItem: (key) => data.get(key) ?? null,
    setItem: (key, value) => data.set(key, String(value)),
    removeItem: (key) => data.delete(key),
  };
  return data;
}

/* Manual clock: timers run only when advance() passes their due time. */
function harness({ mouse = 'open' } = {}) {
  let time = 1000;
  let nextId = 1;
  const timers = new Map();
  const log = [];
  const fakeChannel = (name, readyState) => ({
    readyState,
    send: (bytes) => log.push({ on: name, bytes: [...bytes] }),
  });
  const channel = fakeChannel('reliable', 'open');
  const mouseChannel = fakeChannel('mouse', mouse);
  const sender = createGamepadSender({
    channel,
    mouseChannel,
    now: () => time,
    setTimer: (fn, ms) => {
      const id = nextId++;
      timers.set(id, { fn, at: time + ms });
      return id;
    },
    clearTimer: (id) => timers.delete(id),
  });
  function advance(ms) {
    const end = time + ms;
    for (;;) {
      const due = [...timers].filter(([, t]) => t.at <= end).sort((a, b) => a[1].at - b[1].at)[0];
      if (!due) break;
      timers.delete(due[0]);
      time = due[1].at;
      due[1].fn();
    }
    time = end;
  }
  const take = () => log.splice(0).map(({ on, bytes }) => {
    if (bytes[0] !== 0x21) return { on, type: bytes[0] };
    const view = new DataView(Uint8Array.from(bytes).buffer);
    return { on, seq: view.getUint32(1, true), buttons: view.getUint16(5, true), lx: view.getInt16(7, true) };
  });
  return { sender, channel, mouseChannel, timers, log, advance, take };
}

test('messages have the exact host byte layout', () => {
  assert.deepEqual([...encodeConnect(2)], [0x20, 2]);
  assert.deepEqual([...encodeDisconnect()], [0x22]);
  const bytes = encodeState(0x01020304, {
    buttons: 0xffff, lx: -32768, ly: 32767, rx: 0x1234, ry: -2, lt: 255, rt: 7,
  });
  assert.deepEqual([...bytes], [
    0x21, 4, 3, 2, 1, 0xff, 0x7f, 0x00, 0x80, 0xff, 0x7f, 0x34, 0x12, 0xfe, 0xff, 255, 7,
  ]);
  assert.deepEqual([...encodeState(1, { lx: 1e9, lt: -5, rt: 999 })].slice(7), [255, 127, 0, 0, 0, 0, 0, 0, 0, 255]);
});

test('buttons, triggers and centring are reliable; other stick moves are not', () => {
  const h = harness();
  h.sender.connect(1);
  assert.deepEqual(h.take(), [{ on: 'reliable', type: 0x20 }]);
  h.sender.update({ lx: 100 });
  assert.deepEqual(h.take(), [{ on: 'mouse', seq: 1, buttons: 0, lx: 100 }]);
  h.sender.update({ lx: 100, buttons: 1 });
  assert.deepEqual(h.take(), [{ on: 'reliable', seq: 2, buttons: 1, lx: 100 }]);
  h.sender.update({ lx: 100, buttons: 1, lt: 255 });
  assert.equal(h.take()[0].on, 'reliable');
  h.sender.update({ buttons: 1, lt: 255 });
  assert.deepEqual(h.take(), [{ on: 'reliable', seq: 4, buttons: 1, lx: 0 }]);
  h.sender.update({ buttons: 1, lt: 255 });
  assert.deepEqual(h.take(), []);
});

test('stick moves are paced, keep the newest value, and never overtake a reliable message', () => {
  const h = harness();
  h.sender.connect(1);
  h.sender.update({ lx: 100 });
  h.take();
  h.advance(2);
  h.sender.update({ lx: 200 });
  h.sender.update({ lx: 300 });
  assert.deepEqual(h.take(), []);
  h.advance(6);
  assert.deepEqual(h.take(), [{ on: 'mouse', seq: 2, buttons: 0, lx: 300 }]);
  h.sender.update({ lx: 400 });
  h.sender.update({ lx: 400, buttons: 2 });
  h.advance(20);
  assert.deepEqual(h.take(), [{ on: 'reliable', seq: 3, buttons: 2, lx: 400 }]);
});

test('a held state is resent every 100 ms and timers stop at neutral and disconnect', () => {
  const h = harness();
  h.sender.connect(1);
  h.sender.update({ buttons: 4 });
  h.take();
  h.advance(99);
  assert.deepEqual(h.take(), []);
  h.advance(101);
  assert.deepEqual(h.take().map((m) => [m.on, m.seq, m.buttons]), [['reliable', 2, 4], ['reliable', 3, 4]]);
  h.sender.neutral();
  assert.deepEqual(h.take(), [{ on: 'reliable', seq: 4, buttons: 0, lx: 0 }]);
  assert.equal(h.timers.size, 0);
  h.sender.update({ lx: 5 });
  h.sender.update({ lx: 9 });
  assert.equal(h.timers.size, 2);
  h.take();
  h.sender.disconnect();
  assert.equal(h.timers.size, 0);
  assert.deepEqual(h.take(), [{ on: 'reliable', type: 0x22 }]);
  h.sender.update({ buttons: 1 });
  assert.deepEqual(h.take(), []);
  h.sender.connect(2);
  h.sender.update({ buttons: 1 });
  assert.equal(h.take()[1].seq, 6, 'the sequence continues across connects');
});

test('closed channels are ignored and sticks fall back to the reliable channel', () => {
  const h = harness({ mouse: 'closed' });
  h.sender.connect(1);
  h.take();
  h.sender.update({ lx: 10 });
  assert.equal(h.take()[0].on, 'reliable');
  h.channel.readyState = 'closed';
  h.sender.update({ buttons: 1 });
  h.sender.disconnect();
  assert.deepEqual(h.take(), []);
  h.channel.readyState = 'open';
  h.channel.send = () => { throw new Error('closing'); };
  h.sender.connect(1);
});

test('default components stay apart and clear of the dock', () => {
  const overlaps = (a, b) => a.left < b.left + b.width && b.left < a.left + a.width &&
    a.top < b.top + b.height && b.top < a.top + a.height;
  for (const [width, height] of [[640, 360], [844, 390], [320, 640], [412, 915]]) {
    const orientation = width > height ? 'landscape' : 'portrait';
    const dock = { left: (width - 300) / 2, top: 12, width: 300, height: 56 };
    for (const preset of PRESETS) {
      const layout = defaultLayout(preset, orientation);
      const rects = COMPONENTS.filter(({ id }) => layout[id].visible)
        .map(({ id }) => [id, componentRect(id, layout[id], { width, height })]);
      assert.equal(rects.length, preset === 'generic' ? 6 : 7);
      rects.forEach(([id, rect], index) => {
        const where = `${preset} ${width}x${height} ${id}`;
        assert.ok(!overlaps(rect, dock), `${where} under the dock`);
        for (const [other, otherRect] of rects.slice(index + 1)) {
          assert.ok(!overlaps(rect, otherRect), `${where} overlaps ${other}`);
        }
      });
    }
  }
});

test('rects are clamped inside an offset area', () => {
  const area = { left: 10, top: 20, width: 400, height: 300 };
  assert.deepEqual(componentRect('face', { x: 0, y: 1, scale: 1 }, area), { left: 10, top: 172, width: 148, height: 148 });
  assert.equal(componentRect('face', { x: 1, y: 0, scale: 1 }, area).left, 262);
});

test('layout storage validates each item and reset removes it', () => {
  const key = 'ghostdesk.gamepad.layout.v1.xbox.landscape';
  const defaults = defaultLayout('xbox', 'landscape');
  const moved = { x: 0.5, y: 0.5, scale: 1.8, visible: false };
  const data = fakeStorage({ [key]: '{broken' });
  assert.deepEqual(loadLayout('xbox', 'landscape'), defaults);
  data.set(key, JSON.stringify({
    face: moved,
    dpad: { ...moved, x: 2 },
    centre: { ...moved, scale: 0.5 },
    leftStick: { ...moved, visible: 1 },
    rightStick: { ...moved, y: null },
  }));
  assert.deepEqual(loadLayout('xbox', 'landscape'), { ...defaults, face: moved });
  saveLayout('xbox', 'landscape', { ...defaults, dpad: moved });
  assert.deepEqual(loadLayout('xbox', 'landscape').dpad, moved);
  resetLayout('xbox', 'landscape');
  assert.equal(data.has(key), false);
  delete globalThis.localStorage;
  assert.deepEqual(loadLayout('xbox', 'landscape'), defaults);
});

test('mapping accepts only known controls and codes', () => {
  const data = fakeStorage({ 'ghostdesk.gamepad.mapping.v1': 'null' });
  assert.deepEqual(loadMapping(), DEFAULT_MAPPING);
  saveMapping({ up: 'KeyI', south: '', east: 'MetaLeft', bogus: 'KeyA' });
  assert.deepEqual(loadMapping(), { ...DEFAULT_MAPPING, up: 'KeyI', south: '' });
  assert.equal('bogus' in JSON.parse(data.get('ghostdesk.gamepad.mapping.v1')), false);
  resetMapping();
  assert.equal(data.size, 0);
  assert.ok(Object.values(DEFAULT_MAPPING).every((code) => MAPPABLE_CODES.includes(code)));
  delete globalThis.localStorage;
});

test('sticks resolve to eight directions past the threshold', () => {
  const expected = ['right', 'down,right', 'down', 'down,left', 'left', 'up,left', 'up', 'up,right'];
  expected.forEach((directions, sector) => {
    const angle = sector * Math.PI / 4;
    assert.equal(stickDirections(Math.cos(angle), Math.sin(angle)).join(), directions);
  });
  assert.deepEqual(stickDirections(0, 0), []);
  assert.deepEqual(stickDirections(0.3, 0), []);
  assert.deepEqual(stickDirections(0.3, 0, 0.2), ['right']);
});

test('stick presses start unmapped, also for a mapping stored before they existed', () => {
  const stored = { ...DEFAULT_MAPPING, up: 'KeyI' };
  delete stored.l3;
  delete stored.r3;
  fakeStorage({ 'ghostdesk.gamepad.mapping.v1': JSON.stringify(stored) });
  assert.deepEqual([DEFAULT_MAPPING.l3, DEFAULT_MAPPING.r3], ['', '']);
  assert.deepEqual(loadMapping(), { ...DEFAULT_MAPPING, up: 'KeyI' });
  delete globalThis.localStorage;
});
