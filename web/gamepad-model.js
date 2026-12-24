export const PRESETS = ['xbox', 'playstation', 'generic'];

/* Bit order of the buttons in a 0x21 message. */
export const BUTTON_BITS = [
  'south', 'east', 'west', 'north', 'l1', 'r1', 'select', 'start', 'guide', 'l3', 'r3',
  'dpadUp', 'dpadDown', 'dpadLeft', 'dpadRight',
];

export const COMPONENTS = [
  { id: 'leftStick', width: 132, height: 132 },
  { id: 'rightStick', width: 132, height: 132 },
  { id: 'dpad', width: 128, height: 128 },
  { id: 'face', width: 148, height: 148 },
  { id: 'centre', width: 112, height: 44 },
  { id: 'leftShoulder', width: 64, height: 104 },
  { id: 'rightShoulder', width: 64, height: 104 },
];

const DEFAULTS = {
  landscape: {
    leftStick: [0.13, 0.7, 1],
    rightStick: [0.67, 0.78, 0.8],
    dpad: [0.33, 0.78, 0.8],
    face: [0.87, 0.7, 1],
    centre: [0.5, 0.92, 0.9],
    leftShoulder: [0.07, 0.24, 1],
    rightShoulder: [0.93, 0.24, 1],
  },
  portrait: {
    leftStick: [0.22, 0.8, 1],
    rightStick: [0.76, 0.58, 0.8],
    dpad: [0.22, 0.58, 0.8],
    face: [0.76, 0.8, 1],
    centre: [0.5, 0.95, 0.9],
    leftShoulder: [0.12, 0.4, 1],
    rightShoulder: [0.88, 0.4, 1],
  },
};

export function defaultLayout(preset, orientation) {
  const table = DEFAULTS[orientation] || DEFAULTS.landscape;
  return Object.fromEntries(COMPONENTS.map(({ id }) => {
    const [x, y, scale] = table[id];
    return [id, { x, y, scale, visible: !(preset === 'generic' && id === 'rightStick') }];
  }));
}

const clampTo = (value, min, max) => Math.max(min, Math.min(max, value));

/* area is { left, top, width, height } in px; item x and y place the centre. */
export function componentRect(id, item, area) {
  const base = COMPONENTS.find((component) => component.id === id);
  if (!base) return null;
  const { left = 0, top = 0 } = area;
  const width = Math.min(base.width * item.scale, area.width);
  const height = Math.min(base.height * item.scale, area.height);
  return {
    left: clampTo(left + item.x * area.width - width / 2, left, left + area.width - width),
    top: clampTo(top + item.y * area.height - height / 2, top, top + area.height - height),
    width,
    height,
  };
}

const layoutKey = (preset, orientation) => `ghostdesk.gamepad.layout.v1.${preset}.${orientation}`;
const MAPPING_KEY = 'ghostdesk.gamepad.mapping.v1';

/* Storage can be absent, blocked, full or corrupt; the defaults still work. */
function readJson(key) {
  try {
    return JSON.parse(globalThis.localStorage.getItem(key));
  } catch {
    return null;
  }
}

function writeJson(key, value) {
  try {
    globalThis.localStorage.setItem(key, JSON.stringify(value));
  } catch {}
}

function removeKey(key) {
  try {
    globalThis.localStorage.removeItem(key);
  } catch {}
}

const inRange = (value, min, max) => Number.isFinite(value) && value >= min && value <= max;
const validItem = (item) => Boolean(item) && inRange(item.x, 0, 1) && inRange(item.y, 0, 1) &&
  inRange(item.scale, 0.6, 1.8) && typeof item.visible === 'boolean';

export function loadLayout(preset, orientation) {
  const layout = defaultLayout(preset, orientation);
  const stored = readJson(layoutKey(preset, orientation));
  for (const { id } of COMPONENTS) {
    const item = stored?.[id];
    if (validItem(item)) layout[id] = { x: item.x, y: item.y, scale: item.scale, visible: item.visible };
  }
  return layout;
}

export function saveLayout(preset, orientation, layout) {
  writeJson(layoutKey(preset, orientation), layout);
}

export function resetLayout(preset, orientation) {
  removeKey(layoutKey(preset, orientation));
}

const range = (count, name) => Array.from({ length: count }, (_, index) => name(index));

export const MAPPABLE_CODES = Object.freeze([
  ...range(26, (i) => `Key${String.fromCharCode(65 + i)}`),
  ...range(10, (i) => `Digit${i}`),
  ...range(12, (i) => `F${i + 1}`),
  'ArrowUp', 'ArrowDown', 'ArrowLeft', 'ArrowRight',
  'Space', 'Enter', 'Escape', 'Tab', 'Backspace',
  'ShiftLeft', 'ShiftRight', 'ControlLeft', 'ControlRight', 'AltLeft', 'AltRight',
  'Mouse0', 'Mouse1', 'Mouse2',
  '',
]);

/* up/down/left/right are the left stick. */
export const DEFAULT_MAPPING = Object.freeze({
  up: 'KeyW', down: 'KeyS', left: 'KeyA', right: 'KeyD',
  south: 'Space', east: 'Mouse2', west: 'Mouse0', north: 'Enter',
  select: 'Escape', start: 'Tab',
  l1: 'KeyQ', l2: 'ShiftLeft', r1: 'KeyE', r2: 'ControlLeft',
  dpadUp: 'ArrowUp', dpadDown: 'ArrowDown', dpadLeft: 'ArrowLeft', dpadRight: 'ArrowRight',
  rightUp: '', rightDown: '', rightLeft: '', rightRight: '',
  l3: '', r3: '',
});

function mergeMapping(source) {
  const mapping = { ...DEFAULT_MAPPING };
  for (const id of Object.keys(mapping)) {
    if (MAPPABLE_CODES.includes(source?.[id])) mapping[id] = source[id];
  }
  return mapping;
}

export function loadMapping() {
  return mergeMapping(readJson(MAPPING_KEY));
}

export function saveMapping(mapping) {
  writeJson(MAPPING_KEY, mergeMapping(mapping));
}

export function resetMapping() {
  removeKey(MAPPING_KEY);
}

/* Clockwise from right, because positive y is down. */
const SECTORS = [
  ['right'], ['down', 'right'], ['down'], ['down', 'left'],
  ['left'], ['up', 'left'], ['up'], ['up', 'right'],
];

export function stickDirections(x, y, threshold = 0.35) {
  if (!(Math.hypot(x, y) >= threshold)) return [];
  return [...SECTORS[(Math.round(Math.atan2(y, x) / (Math.PI / 4)) + 8) % 8]];
}
