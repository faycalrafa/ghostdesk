// The trackpad and the typing field of the remote page. Both only hand packets to the sender.

import { button, key, move, scroll, text } from './remote-wire.js';

const SLOW_PX = 4;
const FAST_PX = 24;
const FAST = 2.5;
const TAP_MS = 250;
const TAP_PX = 8;
const DOUBLE_MS = 300;
const SCROLL_PER_PX = 3; // 120 is one notch
const WHEEL_UNITS = 1.2; // a notch of a mouse wheel is 100 px in most browsers
const LINE_PX = 40;
const MOUSE_BUTTONS = [0, 1, 2]; // left, middle, right: the same numbers as in the packet

// Speed 1.0 below 4 px and up to 2.5 above 24 px in one event.
export function speed(distance) {
  const part = Math.max(0, Math.min(1, (distance - SLOW_PX) / (FAST_PX - SLOW_PX)));
  return 1 + part * (FAST - 1);
}

// Keeps what is left of a fraction, so that slow movements are not lost.
function whole() {
  let x = 0;
  let y = 0;
  return (dx, dy) => {
    x += dx;
    y += dy;
    const step = [Math.trunc(x), Math.trunc(y)];
    x -= step[0];
    y -= step[1];
    return step;
  };
}

// `surface` takes the pointer; `sender` is the one of remote-wire.js. Returns { capture(), release() }.
export function createTrackpad(surface, sender) {
  const pointers = new Map(); // id -> { x, y }
  const moved = whole();
  const scrolled = whole();
  let start = 0;
  let travel = 0;
  let most = 0; // fingers in this gesture
  let tapAt = -Infinity;
  let dragging = false;

  const locked = () => document.pointerLockElement === surface;
  const click = (index) => {
    sender.push(button(index, true));
    sender.push(button(index, false));
  };
  const press = (index) => sender.hold(`button ${index}`, button(index, true), button(index, false));
  const lift = (index) => sender.release(`button ${index}`);

  function glide(dx, dy) {
    const factor = speed(Math.hypot(dx, dy));
    const [x, y] = moved(dx * factor, dy * factor);
    if (x || y) sender.push(move(x, y));
  }

  function roll(dx, dy) {
    const [x, y] = scrolled(dx, dy);
    if (x || y) sender.push(scroll(x, y));
  }

  function release() {
    pointers.clear();
    dragging = false;
    for (const index of MOUSE_BUTTONS) lift(index);
  }

  surface.addEventListener('pointerdown', (event) => {
    event.preventDefault();
    if (locked()) {
      if (MOUSE_BUTTONS.includes(event.button)) press(event.button);
      return;
    }
    if (event.pointerType === 'mouse' && event.button !== 0) {
      if (MOUSE_BUTTONS.includes(event.button)) click(event.button);
      return;
    }
    surface.setPointerCapture(event.pointerId);
    pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
    if (pointers.size > 1) {
      most = Math.max(most, pointers.size);
      return;
    }
    start = event.timeStamp;
    travel = 0;
    most = 1;
    dragging = start - tapAt < DOUBLE_MS; // tap, then hold: the left button stays down
    if (dragging) press(0);
  });

  surface.addEventListener('pointermove', (event) => {
    if (locked()) {
      glide(event.movementX, event.movementY);
      return;
    }
    const last = pointers.get(event.pointerId);
    if (!last) return;
    const dx = event.clientX - last.x;
    const dy = event.clientY - last.y;
    pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
    travel += Math.hypot(dx, dy);
    if (most === 1) glide(dx, dy);
    else if (pointers.size > 1) { // fingers up show what is below, as on a touch screen
      roll((-dx * SCROLL_PER_PX) / pointers.size, (-dy * SCROLL_PER_PX) / pointers.size);
    }
  });

  function end(event) {
    if (locked() || event.type === 'pointerup' && event.pointerType === 'mouse' && event.button !== 0) {
      lift(event.button);
      return;
    }
    if (!pointers.delete(event.pointerId) || pointers.size) return;
    const tap = event.type === 'pointerup' && event.timeStamp - start < TAP_MS && travel < TAP_PX * most;
    if (dragging) {
      dragging = false;
      lift(0);
      tapAt = -Infinity;
    } else if (tap && most === 1) {
      click(0);
      tapAt = event.timeStamp;
    } else if (tap && most === 2) {
      click(2);
    }
  }
  surface.addEventListener('pointerup', end);
  surface.addEventListener('pointercancel', end);
  surface.addEventListener('contextmenu', (event) => event.preventDefault());
  surface.addEventListener('wheel', (event) => {
    event.preventDefault();
    const unit = event.deltaMode ? LINE_PX : 1;
    roll(event.deltaX * unit * WHEEL_UNITS, event.deltaY * unit * WHEEL_UNITS);
  }, { passive: false });
  document.addEventListener('pointerlockchange', () => {
    if (!locked()) release();
  });

  return {
    release() {
      if (locked()) document.exitPointerLock();
      release();
    },
    capture() {
      surface.requestPointerLock?.()?.catch?.(() => {});
    },
  };
}

const AS_KEYS = /^(Backspace|Delete|Enter|NumpadEnter|Tab|Arrow(Up|Down|Left|Right)|Home|End|PageUp|PageDown|F\d\d?)$/;
const EDITS = /^(Backspace|Delete|Arrow(Left|Right)|Home|End)$/; // the field shows these too
const MODIFIERS = /^(Shift|Control|Alt|Meta|OS)(Left|Right)$|^(AltRight|CapsLock|NumLock)$/;

export const modifiersOf = (event) =>
  (event.shiftKey ? 1 : 0) | (event.ctrlKey ? 2 : 0) | (event.altKey ? 4 : 0) | (event.metaKey ? 8 : 0);

// Whether a key press goes as a key, and not as the character that it writes. Modifiers alone do
// not go: each key carries those that are held with it.
export function sentAsKey(event) {
  if (event.isComposing || MODIFIERS.test(event.code) || event.key === 'Dead') return false;
  if (AS_KEYS.test(event.code)) return true;
  if (event.getModifierState?.('AltGraph')) return false;
  return event.ctrlKey || event.altKey || event.metaKey;
}

// Each insertion into `field` goes as text; Backspace, Enter, Tab, arrows and shortcuts as keys.
// Escape is not sent: it leaves the field, so that the keyboard is not trapped in it.
export function createTyping(field, sender) {
  const write = (value) => {
    for (const packet of text(value ?? '')) sender.push(packet);
  };
  const lift = (code) => sender.release(`key ${code}`);
  const down = new Set();

  field.addEventListener('keydown', (event) => {
    if (event.code === 'Escape') {
      event.preventDefault();
      field.blur();
      return;
    }
    if (!sentAsKey(event)) return;
    if (!EDITS.test(event.code) || modifiersOf(event) & 14) event.preventDefault();
    const mods = modifiersOf(event);
    down.add(event.code);
    sender.hold(`key ${event.code}`, key(true, mods, event.code), key(false, mods, event.code));
  });
  field.addEventListener('keyup', (event) => {
    if (down.delete(event.code)) lift(event.code);
  });
  field.addEventListener('input', (event) => {
    if (event.isComposing || !event.inputType?.startsWith('insert') || event.inputType === 'insertLineBreak') return;
    write(event.data ?? event.dataTransfer?.getData('text/plain'));
  });
  field.addEventListener('compositionend', (event) => write(event.data));
  field.addEventListener('blur', () => {
    for (const code of down) lift(code);
    down.clear();
  });
}
