// Touch, mouse and keys on the phone's picture, as the packets of the service "remote" (C5), the same bytes as
// desktop/src/shared/hub/remote-wire.js. Nothing here touches the DOM until it is bound.

export const KIND = Object.freeze({ action: 0x10, scroll: 0x13, text: 0x14, key: 0x15, point: 0x16 });
export const ACTION = Object.freeze({ back: 6, home: 7, recents: 18 });
export const REPEAT_MS = 250;
export const MOVE_MS = 1000 / 60;
const TEXT_MAX = 1024;
const DOM_CODE = /^[!-~]{1,24}$/;

const clamp = (value, low, high) => Math.max(low, Math.min(high, Math.round(value) || 0));

/** Where (x, y) of the box is on the contained picture, as parts of 65535; null on the letter boxes. */
export function pictureAt(box, picture, x, y) {
  if (!box.width || !box.height || !picture.width || !picture.height) return null;
  const scale = Math.min(box.width / picture.width, box.height / picture.height);
  const [w, h] = [picture.width * scale, picture.height * scale];
  const px = (x - (box.width - w) / 2) / w;
  const py = (y - (box.height - h) / 2) / h;
  if (px < 0 || px > 1 || py < 0 || py > 1) return null;
  return { x: Math.round(px * 65535), y: Math.round(py * 65535) };
}

export const actionPacket = (code, down) => Uint8Array.of(KIND.action, code, down ? 1 : 0);

/** Phase 0 move, 1 down, 2 up. */
export function pointPacket(phase, x, y) {
  const packet = Uint8Array.of(KIND.point, phase, 0, 0, 0, 0);
  const view = new DataView(packet.buffer);
  view.setUint16(2, clamp(x, 0, 65535));
  view.setUint16(4, clamp(y, 0, 65535));
  return packet;
}

export function scrollPacket(dx, dy) {
  const packet = Uint8Array.of(KIND.scroll, 0, 0, 0, 0);
  const view = new DataView(packet.buffer);
  view.setInt16(1, clamp(dx, -32768, 32767));
  view.setInt16(3, clamp(dy, -32768, 32767));
  return packet;
}

/** One packet for each 1 024 bytes, cut between characters. */
export function textPackets(value) {
  const encoder = new TextEncoder();
  const packets = [];
  let bytes = [];
  const end = () => {
    if (bytes.length) packets.push(Uint8Array.of(KIND.text, ...bytes));
    bytes = [];
  };
  for (const char of String(value).replaceAll('\0', '')) {
    const next = encoder.encode(char);
    if (bytes.length + next.length > TEXT_MAX) end();
    bytes.push(...next);
  }
  end();
  return packets;
}

/** Null for a code that the packet cannot carry. */
export function keyPacket(down, mods, code) {
  if (!DOM_CODE.test(code)) return null;
  return Uint8Array.of(KIND.key, down ? 1 : 0, mods & 15, ...[...code].map((c) => c.charCodeAt(0)));
}

export const modsOf = (e) => (e.shiftKey ? 1 : 0) | (e.ctrlKey ? 2 : 0) | (e.altKey ? 4 : 0) | (e.metaKey ? 8 : 0);

/** What a text field's change means: characters to erase from its end, then text to type. */
export function typed(before, after) {
  const [a, b] = [[...before], [...after]];
  let same = 0;
  while (same < a.length && same < b.length && a[same] === b[same]) same += 1;
  return { back: a.length - same, add: b.slice(same).join('') };
}

/** The finger and the wheel: a held finger is repeated every 250 ms, moves go at most 60 times a second. */
export function createInput({
  send,
  setTimer = (fn, ms) => setTimeout(fn, ms),
  clearTimer = (id) => clearTimeout(id),
  now = () => performance.now(),
}) {
  let held = null;
  let repeat = null;
  let waiting = null; // { move } or { dx, dy }
  let timer = null;
  let last = -Infinity;

  function flush() {
    if (timer !== null) clearTimer(timer);
    timer = null;
    if (!waiting) return;
    last = now();
    send(waiting.move ? pointPacket(0, waiting.move.x, waiting.move.y) : scrollPacket(waiting.dx, waiting.dy));
    waiting = null;
  }
  function later() {
    const wait = last + MOVE_MS - now();
    if (wait <= 0) flush();
    else if (timer === null) timer = setTimer(() => { timer = null; flush(); }, wait);
  }
  function again() {
    repeat = setTimer(() => {
      send(pointPacket(1, held.x, held.y));
      again();
    }, REPEAT_MS);
  }
  function up() {
    if (!held) return;
    flush();
    clearTimer(repeat);
    send(pointPacket(2, held.x, held.y));
    held = null;
  }

  return {
    down(spot) {
      up();
      flush();
      held = { x: spot.x, y: spot.y };
      send(pointPacket(1, held.x, held.y));
      again();
    },
    move(spot) {
      if (held) held = { x: spot.x, y: spot.y };
      if (waiting && !waiting.move) flush();
      waiting = { move: { x: spot.x, y: spot.y } };
      later();
    },
    up,
    scroll(dx, dy) {
      if (waiting?.move) flush();
      waiting = { dx: (waiting?.dx ?? 0) + dx, dy: (waiting?.dy ?? 0) + dy };
      later();
    },
    stop() {
      if (timer !== null) clearTimer(timer);
      if (repeat !== null) clearTimer(repeat);
      timer = null;
      repeat = null;
      waiting = null;
      held = null;
    },
  };
}

/** Pointer and wheel of the surface that lies over the video. `on()` says whether input is wanted. */
export function bindPointer(surface, video, input, on) {
  let finger = null;
  const at = (e) => {
    const box = surface.getBoundingClientRect();
    return pictureAt(box, { width: video.videoWidth, height: video.videoHeight }, e.clientX - box.x, e.clientY - box.y);
  };
  const lift = (e) => {
    if (finger === null || (e && e.pointerId !== finger)) return;
    finger = null;
    input.up();
  };
  surface.addEventListener('pointerdown', (e) => {
    e.preventDefault(); // the hidden text field keeps the focus, and with it the keyboard
    const spot = at(e);
    if (!on() || !spot || e.button !== 0 || finger !== null) return;
    if (document.activeElement === document.body) surface.focus();
    surface.setPointerCapture(e.pointerId);
    finger = e.pointerId;
    input.down(spot);
  });
  surface.addEventListener('pointermove', (e) => {
    const spot = at(e);
    if (!on() || !spot) return;
    if (finger === e.pointerId || (finger === null && e.pointerType === 'mouse')) input.move(spot);
  });
  surface.addEventListener('pointerup', lift);
  surface.addEventListener('pointercancel', lift);
  surface.addEventListener('lostpointercapture', lift);
  surface.addEventListener('contextmenu', (e) => e.preventDefault());
  surface.addEventListener('wheel', (e) => {
    e.preventDefault();
    if (on()) input.scroll(e.deltaX * 1.2, e.deltaY * 1.2);
  }, { passive: false });
  window.addEventListener('blur', () => lift());
}

/** Keys of the surface, and of the hidden text field, where a phone's keyboard writes. */
export function bindKeys(surface, field, send, on) {
  const tap = (code, mods = 0) => {
    for (const down of [true, false]) {
      const packet = keyPacket(down, mods, code);
      if (packet) send(packet);
    }
  };
  const write = (value) => { for (const packet of textPackets(value)) send(packet); };
  const printable = (e) => e.key.length === 1 && !e.ctrlKey && !e.altKey && !e.metaKey;

  surface.addEventListener('keydown', (e) => {
    if (!on() || e.ctrlKey || e.metaKey) return; // the browser's shortcuts stay its own
    e.preventDefault();
    if (printable(e)) write(e.key);
    else tap(e.code, modsOf(e));
  });

  // The field holds one space, so that "erase" changes something even when nothing was typed.
  let before = ' ';
  const reset = () => {
    before = ' ';
    field.value = before;
  };
  field.addEventListener('focus', () => {
    reset();
    field.setSelectionRange(1, 1);
  });
  field.addEventListener('keydown', (e) => {
    if (e.isComposing || e.ctrlKey || e.metaKey || printable(e)) return;
    if (e.key === 'Unidentified' || e.key === 'Process' || e.key === 'Backspace' || e.key === 'Shift') return;
    e.preventDefault();
    if (on()) tap(e.code || e.key, modsOf(e));
    if (e.key === 'Enter') reset();
  });
  field.addEventListener('input', (e) => {
    const { back, add } = typed(before, field.value);
    before = field.value;
    if (on()) {
      for (let i = 0; i < back; i += 1) tap('Backspace');
      write(add);
    }
    if (!e.isComposing && (!before || before.length > 200)) reset();
  });
}
