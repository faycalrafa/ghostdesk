/* Control Center group that maps the Generic controller to keys and mouse buttons. */
import { MAPPABLE_CODES, loadMapping, resetMapping, saveMapping } from './gamepad-model.js';
import { t } from './i18n.js';

const DIRECTIONS = ['gp.up', 'gp.down', 'gp.left', 'gp.right'];
const GROUPS = [
  ['gp.leftStick', ['up', 'down', 'left', 'right', 'l3'], [...DIRECTIONS, 'gp.press']],
  ['gp.face', ['south', 'east', 'west', 'north'], ['gp.bottomButton', 'gp.rightButton', 'gp.leftButton', 'gp.topButton']],
  ['gp.centre', ['select', 'start'], ['gp.select', 'gp.start']],
  ['gp.leftShoulder', ['l1', 'l2'], ['gp.bumper', 'gp.trigger']],
  ['gp.rightShoulder', ['r1', 'r2'], ['gp.bumper', 'gp.trigger']],
  ['gp.dpad', ['dpadUp', 'dpadDown', 'dpadLeft', 'dpadRight'], DIRECTIONS],
  ['gp.rightStick', ['rightUp', 'rightDown', 'rightLeft', 'rightRight', 'r3'], [...DIRECTIONS, 'gp.press']],
];
const MOUSE_KEYS = { '': 'gp.none', Mouse0: 'gp.mouseLeft', Mouse1: 'gp.mouseMiddle', Mouse2: 'gp.mouseRight' };
/* Keycap names. */
const KEYCAPS = {
  ArrowUp: '↑', ArrowDown: '↓', ArrowLeft: '←', ArrowRight: '→', Escape: 'Esc',
  ShiftLeft: 'Shift L', ShiftRight: 'Shift R', ControlLeft: 'Ctrl L', ControlRight: 'Ctrl R',
  AltLeft: 'Alt L', AltRight: 'Alt R',
};

function codeLabel(code) {
  if (code in MOUSE_KEYS) return t(MOUSE_KEYS[code]);
  return KEYCAPS[code] ?? code.replace(/^(Key|Digit)/, '');
}

function element(tag, className, parent, text) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined) node.textContent = text;
  parent?.append(node);
  return node;
}

export function renderMappingSection(parent) {
  const details = element('details', 'gpMapping', parent);
  element('summary', '', details, t('gp.mapping'));
  const mapping = loadMapping();
  const selects = new Map();
  const announce = (detail) => window.dispatchEvent(new CustomEvent('ghostdesk:gamepad-mapping', { detail }));
  for (const [title, ids, labels] of GROUPS) {
    const group = element('div', 'gpMapGroup', details);
    group.setAttribute('role', 'group');
    group.setAttribute('aria-label', t(title));
    element('h4', '', group, t(title));
    ids.forEach((id, index) => {
      const row = element('label', 'ccRow', group);
      element('span', 'ccLabel', row, t(labels[index]));
      const select = element('select', '', row);
      select.dataset.control = id;
      select.setAttribute('aria-label', `${t(title)}: ${t(labels[index])}`);
      for (const code of MAPPABLE_CODES) element('option', '', select, codeLabel(code)).value = code;
      select.value = mapping[id];
      select.onchange = () => {
        mapping[id] = select.value;
        saveMapping(mapping);
        announce({ ...mapping });
      };
      selects.set(id, select);
    });
  }
  const restore = element('button', 'ccBtn ccWide', details, t('gp.mappingReset'));
  restore.type = 'button';
  restore.onclick = () => {
    resetMapping();
    Object.assign(mapping, loadMapping());
    for (const [id, select] of selects) select.value = mapping[id];
    announce({ ...mapping });
  };
  return details;
}
