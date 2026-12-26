/* What a view snapshot means: a controller state, or the keys of the Generic controller. */
import { BUTTON_BITS, stickDirections } from './gamepad-model.js';

const RIGHT_IDS = { up: 'rightUp', down: 'rightDown', left: 'rightLeft', right: 'rightRight' };

/* A view snapshot as a controller state in wire units. */
export function padState({ held, left, right, lt = held.has('l2') ? 1 : 0, rt = held.has('r2') ? 1 : 0 }) {
  const axis = (value) => Math.round(value * 32767);
  return {
    buttons: BUTTON_BITS.reduce((mask, id, bit) => (held.has(id) ? mask | (1 << bit) : mask), 0),
    lx: axis(left.x), ly: axis(left.y), rx: axis(right.x), ry: axis(right.y),
    lt: Math.round(lt * 255), rt: Math.round(rt * 255),
  };
}

/* A view snapshot as the set of mapped key and mouse codes that should be down. */
export function genericCodes({ held, left, right }, mapping) {
  const ids = [
    ...held,
    ...stickDirections(left.x, left.y),
    ...stickDirections(right.x, right.y).map((dir) => RIGHT_IDS[dir]),
  ];
  return new Set(ids.map((id) => mapping[id]).filter(Boolean));
}

/* Presses and releases the difference, so a code shared by two controls goes up
 * only when neither holds it. */
export function createKeyHolder(input) {
  let down = new Set();
  const send = (code, press) => {
    if (code.startsWith('Mouse')) {
      const button = Number(code.slice(5));
      if (press) input.mouseButtonDown(button);
      else input.mouseButtonUp(button);
    } else if (press) input.keyHold(code);
    else input.keyRelease(code);
  };
  return {
    set(codes) {
      const previous = down;
      down = new Set(codes);
      for (const code of previous) if (!down.has(code)) send(code, false);
      for (const code of down) if (!previous.has(code)) send(code, true);
    },
    release() {
      this.set([]);
    },
  };
}
