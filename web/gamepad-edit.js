/* On-screen controller layout editor: moves, resizes and hides whole components. */
import { componentRect, defaultLayout, loadLayout, saveLayout } from './gamepad-model.js';
import { t } from './i18n.js';

const GRID = 8;
const DRAG_SLOP = 4;
const MIN_SCALE = 0.6;
const MAX_SCALE = 1.8;
const HISTORY_MARK = 'ghostdeskGamepadEdit';
const ARROWS = { ArrowLeft: [-GRID, 0], ArrowRight: [GRID, 0], ArrowUp: [0, -GRID], ArrowDown: [0, GRID] };

export const snap = (value, grid = GRID) => Math.round(value / grid) * grid;

/* The item moved by dx, dy px inside area { width, height }, snapped and clamped.
 * A component that would end up under `avoid` (the edit bar) stops below it. */
export function moveItem(item, id, dx, dy, area, { grid = GRID, avoid } = {}) {
  const from = componentRect(id, item, area);
  const at = (left, top) => {
    const moved = {
      ...item,
      x: Math.max(0, Math.min(1, (left + from.width / 2) / area.width)),
      y: Math.max(0, Math.min(1, (top + from.height / 2) / area.height)),
    };
    const rect = componentRect(id, moved, area);
    return {
      rect,
      item: {
        ...item,
        x: (rect.left + rect.width / 2) / area.width,
        y: (rect.top + rect.height / 2) / area.height,
      },
    };
  };
  const result = at(snap(from.left + dx, grid), snap(from.top + dy, grid));
  const { rect } = result;
  const covered = avoid && rect.left < avoid.right && rect.left + rect.width > avoid.left &&
    rect.top < avoid.bottom && rect.top + rect.height > avoid.top;
  if (!covered) return result.item;
  return at(rect.left, Math.ceil((avoid.bottom + GRID) / grid) * grid).item;
}

export function scaleItem(item, delta) {
  const scale = Math.round((item.scale + delta) * 10) / 10;
  return { ...item, scale: Math.max(MIN_SCALE, Math.min(MAX_SCALE, scale)) };
}

/* Working copies per orientation; storage changes only on save(). */
export function createDrafts(preset) {
  const originals = {};
  const drafts = {};
  const get = (orientation) => {
    if (!drafts[orientation]) {
      originals[orientation] = loadLayout(preset, orientation);
      drafts[orientation] = loadLayout(preset, orientation);
    }
    return drafts[orientation];
  };
  return {
    get,
    reset(orientation) {
      get(orientation);
      drafts[orientation] = defaultLayout(preset, orientation);
    },
    save() {
      for (const [orientation, layout] of Object.entries(drafts)) {
        if (JSON.stringify(layout) !== JSON.stringify(originals[orientation])) {
          saveLayout(preset, orientation, layout);
        }
      }
    },
  };
}

function element(tag, className, parent) {
  const node = document.createElement(tag);
  node.className = className;
  parent?.append(node);
  return node;
}

/* render(layout) must draw every component of the layout into `layer`. */
export function openGamepadEditor({ layer, preset, render, getOrientation, onClose }) {
  const drafts = createDrafts(preset);
  let orientation = getOrientation();
  let selected = '';
  let drag = null;
  let open = true;

  const scrim = element('div', 'gpScrim');
  layer.before(scrim);
  const bar = element('div', 'gpEditBar');
  layer.after(bar);
  bar.setAttribute('role', 'toolbar');
  bar.setAttribute('aria-label', t('gp.edit'));
  bar.tabIndex = -1;

  const picked = element('div', 'gpEditGroup gpEditPicked', bar);
  const name = element('span', 'gpEditName', picked);
  name.setAttribute('aria-live', 'polite');
  const actions = element('div', 'gpEditGroup gpEditActions', bar);
  const action = (parent, id, label, onclick) => {
    const node = element('button', 'gpEditButton', parent);
    node.type = 'button';
    node.dataset.edit = id;
    node.textContent = label;
    node.onclick = onclick;
    return node;
  };
  const smaller = action(picked, 'smaller', '−', () => resize(-0.1));
  const larger = action(picked, 'larger', '+', () => resize(0.1));
  for (const [node, key] of [[smaller, 'gp.smaller'], [larger, 'gp.larger']]) {
    node.setAttribute('aria-label', t(key));
    node.title = t(key);
  }
  const visibility = action(picked, 'visibility', t('gp.hide'), () => {
    change((item) => ({ ...item, visible: !item.visible }));
  });
  action(actions, 'reset', t('gp.reset'), () => {
    drafts.reset(orientation);
    paint();
  });
  action(actions, 'cancel', t('gp.cancel'), () => close(false));
  action(actions, 'save', t('gp.save'), () => close(true)).classList.add('gpEditSave');

  const boxes = () => [...layer.querySelectorAll('.gpComponent')];
  const area = () => ({ width: layer.clientWidth, height: layer.clientHeight });

  function barArea() {
    const outer = layer.getBoundingClientRect();
    const rect = bar.getBoundingClientRect();
    return {
      left: rect.left - outer.left, right: rect.right - outer.left,
      top: rect.top - outer.top, bottom: rect.bottom - outer.top,
    };
  }

  function paint() {
    const layout = drafts.get(orientation);
    let title = t(`gp.${preset}`);
    for (const box of boxes()) {
      const id = box.dataset.component;
      const rect = componentRect(id, layout[id], area());
      Object.assign(box.style, {
        left: `${rect.left}px`, top: `${rect.top}px`,
        width: `${rect.width}px`, height: `${rect.height}px`,
      });
      const centre = (rect.left + rect.width / 2) / (area().width || 1);
      box.classList.toggle('gp-atLeft', centre < 0.25);
      box.classList.toggle('gp-atRight', centre > 0.75);
      box.classList.toggle('gp-off', !layout[id].visible);
      box.classList.toggle('gp-selected', id === selected);
      if (id === selected) title = box.getAttribute('aria-label');
    }
    name.textContent = title;
    const item = layout[selected];
    smaller.disabled = !item || item.scale <= MIN_SCALE;
    larger.disabled = !item || item.scale >= MAX_SCALE;
    visibility.disabled = !item;
    visibility.textContent = t(item && !item.visible ? 'gp.show' : 'gp.hide');
  }

  function change(update) {
    const layout = drafts.get(orientation);
    if (!layout[selected]) return;
    layout[selected] = update(layout[selected]);
    paint();
  }

  function resize(delta) {
    change((item) => moveItem(scaleItem(item, delta), selected, 0, 0, area(), { grid: 1, avoid: barArea() }));
  }

  function select(id) {
    selected = id;
    paint();
  }

  function decorate(box) {
    const id = box.dataset.component;
    box.tabIndex = 0;
    element('span', 'gpEditTag', box).textContent = box.getAttribute('aria-label');
    box.addEventListener('focus', () => select(id));
    box.addEventListener('pointerdown', (event) => {
      event.preventDefault();
      if (drag) return;
      select(id);
      try { box.setPointerCapture(event.pointerId); } catch {}
      drag = {
        id, pointer: event.pointerId, x: event.clientX, y: event.clientY,
        item: drafts.get(orientation)[id], moved: false,
      };
    });
    box.addEventListener('pointermove', (event) => {
      if (drag?.pointer !== event.pointerId) return;
      const dx = event.clientX - drag.x;
      const dy = event.clientY - drag.y;
      drag.moved ||= Math.hypot(dx, dy) >= DRAG_SLOP;
      if (!drag.moved) return;
      drafts.get(orientation)[drag.id] = moveItem(drag.item, drag.id, dx, dy, area(), { avoid: barArea() });
      paint();
    });
    for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) {
      box.addEventListener(type, (event) => {
        if (drag?.pointer === event.pointerId) drag = null;
      });
    }
  }

  function draw() {
    drag = null;
    render(drafts.get(orientation));
    for (const box of boxes()) decorate(box);
    paint();
    uncover();
  }

  /* A layout saved on a taller screen can land under the bar: move it out of reach of it. */
  function uncover() {
    const layout = drafts.get(orientation);
    const avoid = barArea();
    for (const { dataset: { component: id } } of boxes()) {
      const rect = componentRect(id, layout[id], area());
      if (rect.top < avoid.bottom && rect.left < avoid.right && rect.left + rect.width > avoid.left) {
        layout[id] = moveItem(layout[id], id, 0, 0, area(), { grid: 1, avoid });
      }
    }
    paint();
  }

  // Keys and touches belong to the editor; nothing may reach the host.
  function onKey(event) {
    event.stopImmediatePropagation();
    if (event.key === 'Tab') return;
    if ((event.key === 'Enter' || event.key === ' ') && bar.contains(event.target)) return;
    event.preventDefault();
    if (event.type !== 'keydown') return;
    if (event.key === 'Escape') close(false);
    const step = ARROWS[event.key];
    if (step && selected) {
      change((item) => moveItem(item, selected, ...step, area(), { grid: 1, avoid: barArea() }));
    }
  }
  const stop = (event) => event.stopPropagation();
  for (const node of [scrim, bar, layer]) {
    for (const type of ['pointerdown', 'pointermove', 'pointerup', 'touchstart', 'touchmove', 'touchend',
      'mousedown', 'mousemove', 'mouseup', 'click', 'wheel']) {
      node.addEventListener(type, stop);
    }
  }

  // Android's Back button pops this entry; it must not reload the desktop.
  const onPop = (event) => {
    event.stopImmediatePropagation();
    close(false, true);
  };

  function close(save, popped = false) {
    if (!open) return;
    open = false;
    if (save) drafts.save();
    window.removeEventListener('keydown', onKey, true);
    window.removeEventListener('keyup', onKey, true);
    window.removeEventListener('popstate', onPop, true);
    if (!popped && history.state?.[HISTORY_MARK]) {
      window.addEventListener('popstate', (event) => event.stopImmediatePropagation(), { capture: true, once: true });
      history.back();
    }
    for (const type of ['pointerdown', 'pointermove', 'pointerup', 'touchstart', 'touchmove', 'touchend',
      'mousedown', 'mousemove', 'mouseup', 'click', 'wheel']) {
      layer.removeEventListener(type, stop);
    }
    scrim.remove();
    bar.remove();
    onClose();
  }

  history.pushState({ [HISTORY_MARK]: true }, '');
  window.addEventListener('keydown', onKey, true);
  window.addEventListener('keyup', onKey, true);
  window.addEventListener('popstate', onPop, true);
  document.activeElement?.blur?.();
  draw();
  bar.focus({ preventScroll: true });

  return {
    cancel: () => close(false),
    resize() {
      const next = getOrientation();
      if (next === orientation) paint();
      else {
        orientation = next;
        draw();
      }
    },
  };
}
