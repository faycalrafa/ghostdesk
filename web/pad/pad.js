/* The viewer's controller as a page of its own: the same view, layouts and editor, with a bridge
 * to the app around it instead of a viewer session.
 *
 * bridge: pad(json, type)   a state { buttons, lx, ly, rx, ry, lt, rt }, sticks -1..1, triggers 0..1
 *         key(code, down)   a key of the Generic controller, as a DOM code
 *         mouse(i, down)    0 left, 1 middle, 2 right
 *         vibrate(ms), preset(name), close() */
import { openGamepadEditor } from '../gamepad-edit.js';
import { createKeyHolder, genericCodes, padState } from '../gamepad-logic.js';
import { PRESETS, loadLayout, loadMapping } from '../gamepad-model.js';
import { createGamepadView } from '../gamepad-view.js';
import { initLanguage, onLanguageChange, t } from '../i18n.js';

const PRESET_KEY = 'ghostdesk.gamepad.preset';
const PAD_TYPES = { xbox: 1, playstation: 2 };
const STICK_GAP_MS = 8;
const GUIDE_TAP_MS = 80;
const REST = { held: new Set(), left: { x: 0, y: 0 }, right: { x: 0, y: 0 } };

const icon = (body, name = '') => `<svg viewBox="0 0 24 24"${name && ` class="${name}"`} aria-hidden="true">${body}</svg>`;
const CLOSE = icon('<path d="M6 6l12 12M18 6 6 18"/>');
const CHEVRON = icon('<path d="m5 9 7 7 7-7"/>', 'padChevron');
const EDIT = icon('<path d="M4 20h4L19 9l-4-4L4 16zM13 7l4 4"/>');
const GUIDE = icon('<path d="M4 11.5 12 4l8 7.5M6.5 9.5V20h11V9.5"/>');
const CHECK = icon('<path d="m5 12.5 4.5 4.5L19 7.5"/>');

/* The snapshot for the bridge. The buttons are those of the viewer's wire state. */
export function bridgeState(snapshot) {
  const { held, left, right } = snapshot;
  return {
    buttons: padState(snapshot).buttons,
    lx: left.x, ly: left.y, rx: right.x, ry: right.y,
    lt: held.has('l2') ? 1 : 0, rt: held.has('r2') ? 1 : 0,
  };
}

/* Stick movement goes at most once in 8 ms and the newest is never lost. A button or trigger
 * goes at once: a tap shorter than the gap must not disappear. */
export function createPadSender(send, {
  now = () => performance.now(), setTimer = setTimeout, clearTimer = clearTimeout,
} = {}) {
  let sent = '';
  let pressed = '';
  let sentAt = -Infinity;
  let waiting = null;
  let timer = null;
  const flush = () => {
    if (timer !== null) clearTimer(timer);
    timer = null;
    const text = JSON.stringify(waiting);
    if (text === sent) return;
    sent = text;
    sentAt = now();
    send(text);
  };
  return (state) => {
    waiting = state;
    const buttons = `${state.buttons} ${state.lt} ${state.rt}`;
    const changed = buttons !== pressed;
    pressed = buttons;
    const wait = sentAt + STICK_GAP_MS - now();
    if (changed || wait <= 0) flush();
    else if (timer === null) timer = setTimer(flush, wait);
  };
}

function storedPreset(fallback) {
  try {
    const stored = localStorage.getItem(PRESET_KEY);
    if (PRESETS.includes(stored)) return stored;
  } catch {}
  return PRESETS.includes(fallback) ? fallback : 'xbox';
}

/* Fills `bar` and `layer`. `preset` is used until one was chosen here. */
export function mountPad({ layer, bar, bridge, preset: first }) {
  let preset = storedPreset(first);
  let mapping = loadMapping();
  let layout = null;
  let orientation = '';
  let editor = null;
  let physical = false;
  let guide = false;
  let snapshot = REST;

  const keys = createKeyHolder({
    keyHold: (code) => bridge.key(code, true),
    keyRelease: (code) => bridge.key(code, false),
    mouseButtonDown: (i) => bridge.mouse(i, true),
    mouseButtonUp: (i) => bridge.mouse(i, false),
  });
  const sendPad = createPadSender((text) => bridge.pad(text, PAD_TYPES[preset]));

  function push() {
    if (preset === 'generic') keys.set(genericCodes(snapshot, mapping));
    else sendPad(bridgeState(guide ? { ...snapshot, held: new Set([...snapshot.held, 'guide']) } : snapshot));
  }

  const view = createGamepadView({
    layer,
    onPress: () => bridge.vibrate(8),
    onInput(next) {
      if (editor || physical) return;
      snapshot = next;
      push();
    },
  });

  /* What was held is let go on the other device before anything else changes. */
  function releaseEverything() {
    view.releaseAll();
    guide = false;
    guideButton.classList.remove('pressed');
    snapshot = REST;
    if (!physical) push();
  }

  const currentOrientation = () => (layer.clientWidth > layer.clientHeight ? 'landscape' : 'portrait');

  function draw() {
    orientation = currentOrientation();
    layout = loadLayout(preset, orientation);
    view.render(preset, layout, mapping);
  }

  function button(parent, className, onclick) {
    const element = document.createElement('button');
    element.type = 'button';
    element.className = className;
    element.onclick = onclick;
    parent.append(element);
    return element;
  }
  function group(className) {
    const element = document.createElement('div');
    element.className = className;
    bar.append(element);
    return element;
  }

  const start = group('padGroup');
  const closeButton = button(start, 'padButton padIcon', () => {
    releaseEverything();
    bridge.close();
  });
  const presetButton = button(start, 'padButton', () => (menu.hidden ? openMenu() : closeMenu(true)));
  presetButton.setAttribute('aria-haspopup', 'menu');
  presetButton.setAttribute('aria-expanded', 'false');
  const guideButton = button(bar, 'padButton padGuide', (event) => {
    // Only from a screen reader or a keyboard; a finger has no click of its own here.
    if (event?.detail) return;
    holdGuide(true);
    setTimeout(() => holdGuide(false), GUIDE_TAP_MS);
  });
  const end = group('padGroup padEnd');
  const editButton = button(end, 'padButton', () => startEditing());
  const menu = group('padMenu');
  menu.setAttribute('role', 'menu');
  menu.hidden = true;
  const note = document.createElement('p');
  note.className = 'padNote';
  note.setAttribute('role', 'status');
  layer.after(note);

  function holdGuide(down) {
    if (guide === down || preset === 'generic' || physical || editor) return;
    guide = down;
    guideButton.classList.toggle('pressed', down);
    if (down) bridge.vibrate(8);
    push();
  }
  guideButton.addEventListener('pointerdown', (event) => {
    event.preventDefault();
    try { guideButton.setPointerCapture(event.pointerId); } catch {}
    holdGuide(true);
  });
  for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) {
    guideButton.addEventListener(type, () => holdGuide(false));
  }

  function label() {
    const name = t(`gp.${preset}`);
    bar.setAttribute('role', 'toolbar');
    bar.setAttribute('aria-label', t('gp.button'));
    closeButton.innerHTML = CLOSE;
    closeButton.setAttribute('aria-label', t('pad.close'));
    presetButton.innerHTML = `<span></span>${CHEVRON}`;
    presetButton.firstChild.textContent = name;
    presetButton.setAttribute('aria-label', `${t('pad.preset')}: ${name}`);
    guideButton.innerHTML = GUIDE;
    guideButton.setAttribute('aria-label', t('pad.guide'));
    guideButton.hidden = physical || preset === 'generic';
    editButton.innerHTML = `${EDIT}<span></span>`;
    editButton.lastChild.textContent = t('gp.edit');
    editButton.setAttribute('aria-label', t('gp.edit'));
    editButton.hidden = physical;
    menu.setAttribute('aria-label', t('pad.preset'));
    note.textContent = physical ? t('pad.controller') : '';
  }

  function openMenu() {
    releaseEverything();
    menu.replaceChildren();
    for (const name of PRESETS) {
      const item = button(menu, 'padMenuItem', () => {
        closeMenu(true);
        choose(name);
      });
      item.setAttribute('role', 'menuitemradio');
      item.setAttribute('aria-checked', String(name === preset));
      item.dataset.preset = name;
      item.innerHTML = `<span></span>${CHECK}`;
      item.firstChild.textContent = t(`gp.${name}`);
    }
    menu.hidden = false;
    presetButton.setAttribute('aria-expanded', 'true');
    menu.children[PRESETS.indexOf(preset)].focus({ preventScroll: true });
  }

  function closeMenu(focus = false) {
    if (menu.hidden) return;
    menu.hidden = true;
    presetButton.setAttribute('aria-expanded', 'false');
    if (focus) presetButton.focus({ preventScroll: true });
  }

  menu.addEventListener('keydown', (event) => {
    const items = [...menu.children];
    const at = items.indexOf(document.activeElement);
    const next = {
      ArrowDown: (at + 1) % items.length, ArrowUp: (at <= 0 ? items.length : at) - 1, Home: 0, End: items.length - 1,
    }[event.key];
    if (event.key === 'Escape') closeMenu(true);
    else if (next !== undefined) items[next].focus();
    else return;
    event.preventDefault();
    event.stopPropagation();
  });
  document.addEventListener('pointerdown', (event) => {
    if (!menu.contains(event.target) && !presetButton.contains(event.target)) closeMenu();
  }, true);

  function choose(name) {
    if (name === preset) return;
    releaseEverything();
    preset = name;
    try { localStorage.setItem(PRESET_KEY, name); } catch {}
    bridge.preset(name);
    if (!physical) draw();
    label();
  }

  /* As in the viewer: nothing is sent until the editor closes. */
  function startEditing() {
    if (editor || physical) return;
    closeMenu();
    releaseEverything();
    document.body.classList.add('gp-editing');
    editor = openGamepadEditor({
      layer, preset,
      getOrientation: currentOrientation,
      render(next) {
        const all = Object.entries(next).map(([id, item]) => [id, { ...item, visible: true }]);
        view.render(preset, Object.fromEntries(all), mapping);
      },
      onClose() {
        document.body.classList.remove('gp-editing');
        editor = null;
        if (physical) view.clear();
        else draw();
        editButton.focus({ preventScroll: true });
      },
    });
  }

  for (const type of ['touchstart', 'mousedown', 'contextmenu']) {
    layer.addEventListener(type, (event) => event.preventDefault(), { passive: false });
  }
  document.addEventListener('visibilitychange', releaseEverything);
  window.addEventListener('blur', releaseEverything);
  window.addEventListener('pagehide', releaseEverything);
  window.addEventListener('resize', () => {
    closeMenu();
    if (editor) editor.resize();
    else if (physical) return;
    else if (currentOrientation() === orientation) view.place(layout);
    else {
      releaseEverything();
      draw();
    }
  });
  onLanguageChange(() => {
    label();
    if (!editor && !physical) draw();
  });

  draw();
  label();
  bridge.preset(preset);

  return {
    /* A real controller is used, or no longer. */
    setPhysical(on) {
      if (Boolean(on) === physical) return;
      closeMenu();
      editor?.cancel();
      releaseEverything();
      physical = Boolean(on);
      layer.hidden = physical;
      if (physical) view.clear();
      else draw();
      label();
    },
    /* Closes what is open; false when nothing was. */
    back() {
      if (editor) editor.cancel();
      else if (!menu.hidden) closeMenu(true);
      else return false;
      return true;
    },
  };
}

/* The page of the phone app. */
if (globalThis.document?.documentElement?.dataset?.pad !== undefined) {
  const bridge = window.GhostDeskPad;
  await Promise.race([initLanguage(), new Promise((done) => { setTimeout(done, 1000); })]).catch(() => {});
  const pad = mountPad({
    layer: document.getElementById('gamepadLayer'),
    bar: document.getElementById('padBar'),
    bridge: {
      pad: (json, type) => bridge?.pad(json, type),
      key: (code, down) => bridge?.key(code, down),
      mouse: (i, down) => bridge?.mouse(i, down),
      vibrate: (ms) => bridge?.vibrate(ms),
      preset: (name) => bridge?.preset(name),
      close: () => bridge?.close(),
    },
    preset: new URLSearchParams(window.location.search).get('preset'),
  });
  window.padPhysical = pad.setPhysical;
  window.padBack = pad.back;
}
