/* On-screen controller: draws the components and turns touches into a snapshot
 * { held: Set of control ids, left: {x,y}, right: {x,y} } with sticks in -1..1. */
import { COMPONENTS, componentRect, stickDirections } from './gamepad-model.js';
import { t } from './i18n.js';

const DOUBLE_TAP_MS = 300;
const FACE_HIT = 0.62;
const LABEL_KEYS = {
  leftStick: 'gp.leftStick', rightStick: 'gp.rightStick', dpad: 'gp.dpad', face: 'gp.face',
  centre: 'gp.centre', leftShoulder: 'gp.leftShoulder', rightShoulder: 'gp.rightShoulder',
};

const svg = (body, box = '0 0 24 24') => `<svg viewBox="${box}" aria-hidden="true">${body}</svg>`;
const PS_SHAPES = {
  south: ['✕', svg('<path d="M6 6l12 12M18 6 6 18"/>')],
  east: ['○', svg('<circle cx="12" cy="12" r="7.5"/>')],
  west: ['□', svg('<rect x="5.5" y="5.5" width="13" height="13"/>')],
  north: ['△', svg('<path d="M12 4.5 20 18H4z"/>')],
};
const PAD_LABELS = {
  xbox: {
    south: 'A', east: 'B', west: 'X', north: 'Y', l1: 'LB', l2: 'LT', r1: 'RB', r2: 'RT',
    select: ['View', svg('<rect x="4" y="4" width="11" height="11" rx="1.5"/><path d="M9 19h9.5a1.5 1.5 0 0 0 1.5-1.5V9"/>')],
    start: ['Menu', svg('<path d="M5 7h14M5 12h14M5 17h14"/>')],
  },
  playstation: {
    ...PS_SHAPES, l1: 'L1', l2: 'L2', r1: 'R1', r2: 'R2',
    select: ['Create', svg('<path d="M12 5v6M6 8l2.5 4.5M18 8l-2.5 4.5M5 18h14"/>')],
    start: ['Options', svg('<path d="M7 7h10M7 12h10M7 17h10"/>')],
  },
};

/* The first entry of a mouse glyph is its string key, translated at render time. */
const mouseGlyph = (name, filled) => [name, svg(
  `<rect x="6" y="3" width="12" height="18" rx="6"/><path d="M12 3v7M6 10h12"/>${filled}`,
)];
const KEY_LABELS = {
  Mouse0: mouseGlyph('gp.mouseLeft', '<path class="fill" d="M12 3a6 6 0 0 0-6 6v1h6z"/>'),
  Mouse1: mouseGlyph('gp.mouseMiddle', '<rect class="fill" x="10.5" y="4.5" width="3" height="5" rx="1.5"/>'),
  Mouse2: mouseGlyph('gp.mouseRight', '<path class="fill" d="M12 3a6 6 0 0 1 6 6v1h-6z"/>'),
  Space: 'Space', Enter: 'Enter', Escape: 'Esc', Tab: 'Tab', Backspace: 'Bksp',
  ShiftLeft: 'Shift', ShiftRight: 'Shift', ControlLeft: 'Ctrl', ControlRight: 'Ctrl',
  AltLeft: 'Alt', AltRight: 'Alt', ArrowUp: '↑', ArrowDown: '↓', ArrowLeft: '←', ArrowRight: '→',
};

/* What a control shows: [accessible name, inner markup]. */
export function controlLabel(preset, id, mapping) {
  if (preset !== 'generic') {
    const label = PAD_LABELS[preset][id];
    return Array.isArray(label) ? label : [label, label];
  }
  const code = mapping[id] || '';
  const label = KEY_LABELS[code] ?? code.replace(/^(Key|Digit)/, '');
  if (!Array.isArray(label)) return [label, label];
  return code.startsWith('Mouse') ? [t(label[0]), label[1]] : label;
}

function node(tag, className, parent) {
  const element = document.createElement(tag);
  element.className = className;
  parent?.append(element);
  return element;
}

const DPAD_ART = svg(
  '<path class="gpCross" d="M36 3h28v33h33v28H64v33H36V64H3V36h33z"/>' +
  '<path class="gpArrow" data-dir="dpadUp" d="M50 12l8 11H42z"/>' +
  '<path class="gpArrow" data-dir="dpadDown" d="M50 88l-8-11h16z"/>' +
  '<path class="gpArrow" data-dir="dpadLeft" d="M12 50l11-8v16z"/>' +
  '<path class="gpArrow" data-dir="dpadRight" d="M88 50l-11 8V42z"/>',
  '0 0 100 100',
);
const DPAD_IDS = { up: 'dpadUp', down: 'dpadDown', left: 'dpadLeft', right: 'dpadRight' };

export function createGamepadView({ layer, onInput, onPress }) {
  const held = new Map(); // control key -> Set of ids it holds
  const sticks = { left: { x: 0, y: 0 }, right: { x: 0, y: 0 } };
  const pointers = new Map(); // pointerId -> { element, cancel }
  let parts = [];
  let buttons = new Map(); // id -> element

  function snapshot() {
    const ids = new Set();
    for (const set of held.values()) for (const id of set) ids.add(id);
    return { held: ids, left: { ...sticks.left }, right: { ...sticks.right } };
  }

  function paint() {
    const { held: ids } = snapshot();
    for (const [id, element] of buttons) element.classList.toggle('pressed', ids.has(id));
  }

  function setHeld(key, ids) {
    const before = snapshot().held;
    if (ids.length) held.set(key, new Set(ids));
    else held.delete(key);
    if (ids.some((id) => !before.has(id))) onPress?.();
    paint();
    onInput(snapshot());
  }

  /* One control, one pointer: capture it until it lifts, cancels or is released. */
  function track(element, { down, move, up }) {
    let active = null;
    const end = (event) => {
      if (active === null || (event && event.pointerId !== active)) return;
      const id = active;
      active = null;
      pointers.delete(id);
      try { element.releasePointerCapture(id); } catch {}
      element.classList.remove('active');
      up();
    };
    element.addEventListener('pointerdown', (event) => {
      event.preventDefault();
      event.stopPropagation();
      if (active !== null) return;
      active = event.pointerId;
      pointers.set(active, { cancel: () => end() });
      try { element.setPointerCapture(active); } catch {}
      element.classList.add('active');
      down(event);
    });
    element.addEventListener('pointermove', (event) => {
      if (event.pointerId !== active) return;
      event.preventDefault();
      event.stopPropagation();
      move?.(event);
    });
    for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) {
      element.addEventListener(type, end);
    }
  }

  function offset(element, event) {
    const rect = element.getBoundingClientRect();
    const radius = rect.width / 2 || 1;
    let x = (event.clientX - rect.left - rect.width / 2) / radius;
    let y = (event.clientY - rect.top - rect.height / 2) / radius;
    const length = Math.hypot(x, y);
    if (length > 1) {
      x /= length;
      y /= length;
    }
    return { x, y };
  }

  function buildStick(box, side, preset, mapping) {
    const base = node('div', 'gpControl gpStick', box);
    const knob = node('span', 'gpKnob', base);
    const click = side === 'left' ? 'l3' : 'r3';
    let lastDown = -Infinity;
    const place = (value) => {
      sticks[side] = value;
      // The knob is 46% of the base, so this keeps it inside the ring.
      knob.style.transform = `translate(${value.x * 58}%, ${value.y * 58}%)`;
      onInput(snapshot());
    };
    track(base, {
      down(event) {
        const now = performance.now();
        const double = now - lastDown <= DOUBLE_TAP_MS;
        lastDown = double ? -Infinity : now;
        sticks[side] = offset(base, event);
        // A Generic press with no key mapped does nothing, so it gives no feedback.
        if (double && (preset !== 'generic' || mapping[click])) {
          base.classList.add('clicked');
          setHeld(click, [click]);
        }
        place(sticks[side]);
      },
      move: (event) => place(offset(base, event)),
      up() {
        base.classList.remove('clicked');
        sticks[side] = { x: 0, y: 0 };
        setHeld(click, []);
        place(sticks[side]);
      },
    });
  }

  function buildDpad(box) {
    const pad = node('div', 'gpControl gpDpad', box);
    pad.innerHTML = DPAD_ART;
    for (const arrow of pad.querySelectorAll('[data-dir]')) buttons.set(arrow.dataset.dir, arrow);
    let current = '';
    const aim = (event) => {
      const { x, y } = offset(pad, event);
      const ids = stickDirections(x, y, 0.2).map((dir) => DPAD_IDS[dir]);
      if (ids.join() === current) return;
      current = ids.join();
      setHeld('dpad', ids);
    };
    track(pad, {
      down: aim,
      move: aim,
      up() {
        current = '';
        setHeld('dpad', []);
      },
    });
  }

  function button(parent, id, preset, mapping, className) {
    const element = node('button', `gpControl gpButton ${className}`, parent);
    element.type = 'button';
    element.tabIndex = -1;
    const [name, markup] = controlLabel(preset, id, mapping);
    if (name) element.setAttribute('aria-label', name);
    element.innerHTML = markup;
    element.dataset.id = id;
    buttons.set(id, element);
    return element;
  }

  /* A finger that slides onto another face button moves the press there. */
  function faceUnder(face, event) {
    for (const element of face.children) {
      const rect = element.getBoundingClientRect();
      const distance = Math.hypot(
        event.clientX - rect.left - rect.width / 2,
        event.clientY - rect.top - rect.height / 2,
      );
      if (distance <= rect.width * FACE_HIT) return element.dataset.id;
    }
    return '';
  }

  function buildFace(box, preset, mapping) {
    for (const id of ['north', 'west', 'east', 'south']) {
      const element = button(box, id, preset, mapping, `gpFaceButton gp-${id}`);
      let current = id;
      const key = `face-${id}`;
      track(element, {
        down() {
          current = id;
          setHeld(key, [id]);
        },
        move(event) {
          const next = faceUnder(box, event);
          if (!next || next === current) return;
          current = next;
          setHeld(key, [next]);
        },
        up: () => setHeld(key, []),
      });
    }
  }

  function buildButtons(box, ids, preset, mapping, className) {
    for (const id of ids) {
      track(button(box, id, preset, mapping, className), {
        down: () => setHeld(id, [id]),
        up: () => setHeld(id, []),
      });
    }
  }

  const BUILDERS = {
    leftStick: (box, p, m) => buildStick(box, 'left', p, m),
    rightStick: (box, p, m) => buildStick(box, 'right', p, m),
    dpad: (box) => buildDpad(box),
    face: (box, preset, mapping) => buildFace(box, preset, mapping),
    centre: (box, p, m) => buildButtons(box, ['select', 'start'], p, m, 'gpCentreButton'),
    leftShoulder: (box, p, m) => buildButtons(box, ['l2', 'l1'], p, m, 'gpShoulderButton'),
    rightShoulder: (box, p, m) => buildButtons(box, ['r2', 'r1'], p, m, 'gpShoulderButton'),
  };

  function releaseAll() {
    for (const { cancel } of [...pointers.values()]) cancel();
  }

  function place(layout) {
    const area = { left: 0, top: 0, width: layer.clientWidth, height: layer.clientHeight };
    for (const { id, box } of parts) {
      const rect = componentRect(id, layout[id], area);
      Object.assign(box.style, {
        left: `${rect.left}px`, top: `${rect.top}px`,
        width: `${rect.width}px`, height: `${rect.height}px`,
      });
    }
  }

  function clear() {
    releaseAll();
    parts = [];
    buttons = new Map();
    layer.replaceChildren();
  }

  function render(preset, layout, mapping) {
    clear();
    for (const { id } of COMPONENTS) {
      if (!layout[id].visible) continue;
      const box = node('div', `gpComponent gp-${id}`, layer);
      box.dataset.component = id;
      box.setAttribute('role', 'group');
      box.setAttribute('aria-label', t(LABEL_KEYS[id]));
      BUILDERS[id](box, preset, mapping);
      parts.push({ id, box });
    }
    place(layout);
  }

  return { render, place, releaseAll, clear };
}
