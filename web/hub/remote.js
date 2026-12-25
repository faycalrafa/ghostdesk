// The remote tab of a device: directional pad, trackpad, keyboard and a controller of this computer.
// The channel opens only when the user presses Connect, and closes when the tab or window is left.

import { t } from '../i18n.js';
import { setGhost } from '../ghost.js';
import { createPhysicalPad } from '../gamepad-physical.js';
import { createGamepadSender } from '../gamepad-wire.js';
import { padState } from '../gamepad.js';
import { shownName } from './hub-model.js';
import { createTrackpad, createTyping } from './remote-pad.js';
import { ACTION, action, createRemoteSender, pad } from './remote-wire.js';

const VIEWS = ['remote', 'trackpad', 'keyboard', 'gamepad'];
const NO_REPEAT = new Set([ACTION.home]); // each repeat would press it again
const REAL_KEYS = {
  ArrowUp: ACTION.up, ArrowDown: ACTION.down, ArrowLeft: ACTION.left, ArrowRight: ACTION.right,
  Enter: ACTION.ok, NumpadEnter: ACTION.ok, Escape: ACTION.back, Space: ACTION.playPause, KeyM: ACTION.mute,
};
const BUTTONS = { // area -> [name, sign or null for its translated name]
  dpad: [['up', '▲'], ['left', '◀'], ['ok', null], ['right', '▶'], ['down', '▼']],
  nav: [['back', null], ['home', null], ['menu', null]],
  volume: [['volumeUp', '+'], ['mute', null], ['volumeDown', '−']],
  media: [['previous', '⏮︎'], ['playPause', '⏯︎'], ['next', '⏭︎']],
};
// The order of the standard layout of the browser, as bits of the controller message.
const STANDARD_BITS = { 0: 0, 1: 1, 2: 2, 3: 3, 4: 4, 5: 5, 8: 6, 9: 7, 16: 8, 10: 9, 11: 10, 12: 11, 13: 12, 14: 13, 15: 14 };
const WHY = {
  permission: 'declined', declined: 'declined', unavailable: 'unavailable', full: 'full', invalid: 'update',
};

function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text !== undefined) el.textContent = text;
  return el;
}

function control(className) {
  const el = element('button', className);
  el.type = 'button';
  return el;
}

// The first controller of this computer, as the message gamepad-physical.js reads.
function controllerState(source) {
  if (!source) return { connected: false };
  const value = (i) => source.buttons[i]?.value ?? 0;
  let buttons = 0;
  for (const [from, bit] of Object.entries(STANDARD_BITS)) {
    if (source.buttons[from]?.pressed) buttons |= 1 << bit;
  }
  const [lx = 0, ly = 0, rx = 0, ry = 0] = source.axes.map((v) => (Math.abs(v) < 0.08 ? 0 : v));
  return { connected: true, buttons, lx, ly, rx, ry, lt: value(6), rt: value(7) };
}

// `api` is { post(path, body), say(text) }. Returns { update(device, state), leave() }.
export function mountRemote(root, api, first) {
  let device = first ?? null;
  let state = null;
  let view = 'remote';
  let asked = ''; // the device this page has asked to control and not yet closed
  let frame = 0;
  let controller = '';

  const sender = createRemoteSender({ post: api.post, onError: (error) => api.say(error.message || t('hub.failed')) });
  const session = () => state?.services?.remote?.sessions?.find((entry) => entry.id === device?.id);
  const open = () => session()?.state === 'open';

  const post = (name, body) => api.post(`remote/${name}`, body)
    .catch((error) => api.say(error.message || t('hub.failed')));

  const box = element('div', 'remote');
  const controls = element('div', 'remoteRow');
  const stop = control('hubButton');
  controls.append(stop);
  const status = element('p', 'hubHint');
  status.setAttribute('role', 'status');
  const note = element('p', 'remoteNote');
  const connect = control('hubButton hubPrimary');
  const tabs = element('div', 'hubTabs');
  tabs.setAttribute('role', 'tablist');
  const tabButtons = VIEWS.map((name) => {
    const tab = control('hubButton');
    tab.role = 'tab';
    tab.addEventListener('click', () => show(name));
    tabs.append(tab);
    return tab;
  });
  const panes = Object.fromEntries(VIEWS.map((name) => [name, element('div', `remotePane remote-${name}`)]));

  const named = []; // [button, name, sign]
  for (const [area, entries] of Object.entries(BUTTONS)) {
    const group = element('div', `remote-${area}`);
    for (const [name, sign] of entries) {
      const el = control(`hubButton remoteKey remote-${name}`);
      named.push([el, name, sign]);
      bindKey(el, ACTION[name]);
      group.append(el);
    }
    panes.remote.append(group);
  }

  const surface = element('div', 'remoteSurface');
  const padHint = element('p', 'hubHint');
  const capture = control('hubButton');
  panes.trackpad.append(surface, padHint, capture);
  const trackpad = createTrackpad(surface, sender);
  capture.addEventListener('click', () => trackpad.capture());

  const field = element('textarea', 'chatInput');
  field.rows = 4;
  field.autocomplete = 'off';
  field.spellcheck = false;
  const typeHint = element('p', 'hubHint');
  panes.keyboard.append(field, typeHint);
  createTyping(field, sender);

  const ghostBox = element('div', 'hubEmpty');
  const ghost = element('span', 'gdGhost');
  const padText = element('p');
  ghostBox.append(ghost, padText);
  panes.gamepad.append(ghostBox);
  const wire = createGamepadSender({
    channel: { readyState: 'open', send: (bytes) => sender.push(pad(bytes)) },
  });
  const physical = createPhysicalPad({
    isActive: () => true,
    isPaused: () => !document.hasFocus() || Boolean(document.querySelector('dialog[open]')),
    onFirstPress() {},
    onInput: (snapshot) => wire.update(padState(snapshot)),
    onLost: () => wire.disconnect(),
  });

  box.append(controls, status, note, connect, tabs, ...Object.values(panes));

  // A key of the remote is down as long as its button, or the real key, is.
  function down(code) {
    if (NO_REPEAT.has(code)) sender.push(action(code, true));
    else sender.hold(`action ${code}`, action(code, true), action(code, false));
  }
  function up(code) {
    if (NO_REPEAT.has(code)) sender.push(action(code, false));
    else sender.release(`action ${code}`);
  }
  function bindKey(el, code) {
    let pressed = false;
    const lift = () => {
      if (pressed) up(code);
      pressed = false;
    };
    el.addEventListener('pointerdown', (event) => {
      if (event.button !== 0) return;
      el.setPointerCapture(event.pointerId);
      pressed = true;
      down(code);
    });
    el.addEventListener('pointerup', lift);
    el.addEventListener('pointercancel', lift);
    el.addEventListener('click', (event) => {
      if (event.detail !== 0) return; // a pointer has done it already
      down(code);
      up(code);
    });
  }

  function typing(target) {
    return target instanceof Element && Boolean(target.closest('input, textarea, select, dialog'));
  }

  const realKeys = new Map(); // code -> action
  document.addEventListener('keydown', (event) => {
    const code = REAL_KEYS[event.code];
    if (!code || view !== 'remote' || !box.isConnected || !open() || typing(event.target)) return;
    if (event.ctrlKey || event.altKey || event.metaKey || event.shiftKey) return;
    const onButton = event.target instanceof Element && Boolean(event.target.closest('button, summary, a'));
    // Enter presses the focused button, and so does Space outside the remote.
    if (onButton && (code === ACTION.ok || code === ACTION.playPause && !box.contains(event.target))) return;
    event.preventDefault();
    if (event.repeat) return;
    realKeys.set(event.code, code);
    down(code);
  });
  document.addEventListener('keyup', (event) => {
    const code = realKeys.get(event.code);
    if (!code) return;
    event.preventDefault();
    realKeys.delete(event.code);
    up(code);
  });

  function releaseInput() {
    realKeys.clear();
    trackpad.release();
    physical.interrupt();
    wire.neutral();
    sender.releaseAll();
  }

  function dropController() {
    cancelAnimationFrame(frame);
    frame = 0;
    if (!controller) return;
    physical.receive({ connected: false });
    controller = '';
  }

  // Runs while the controller view of an open session is shown.
  function poll() {
    const source = [...(navigator.getGamepads?.() ?? [])].find((entry) => entry?.connected);
    const id = source?.id ?? '';
    if (id !== controller) {
      if (controller) physical.receive({ connected: false });
      controller = id;
      if (id) wire.connect(/054c|dualsense|dualshock|playstation/i.test(id) ? 2 : 1);
      renderController();
    }
    if (source) physical.receive(controllerState(source));
    frame = requestAnimationFrame(poll);
  }

  function renderController() {
    const can = !open() || session().gamepad;
    ghost.hidden = Boolean(controller) && can;
    if (!ghost.hidden) setGhost(ghost, 'calm');
    padText.textContent = !can ? t('hub.remote.noGamepad', { name: shownName(device.name) })
      : controller ? t('hub.remote.controller', { controller: shownName(controller) }) : t('hub.remote.noController');
  }

  function show(name) {
    if (name !== view) releaseInput();
    view = name;
    render();
  }

  // Ends the session of this page. `keepalive` lets the request outlive a closing window.
  function close() {
    const id = asked;
    if (!id) return;
    asked = '';
    dropController();
    trackpad.release();
    realKeys.clear();
    sender.stop();
    if (document.visibilityState === 'hidden') {
      fetch('/api/hub/remote/close', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ id }), keepalive: true,
      }).catch(() => {});
    } else {
      post('close', { id });
    }
  }

  function statusText(name) {
    const current = session();
    if (device.relation === 'stranger') return t('hub.remote.strangers');
    if (!current) return device.online ? '' : t('hub.remote.offline', { name });
    if (current.state === 'opening') return t('hub.remote.waiting', { name });
    if (current.state === 'open') return t('hub.remote.connected', { name });
    if (!current.why) return '';
    return t(`hub.remote.${WHY[current.why] ?? 'ended'}`, { name });
  }

  function noteText(name) {
    const current = session();
    if (!open()) return '';
    const lines = [];
    const need = { accessibility: 'needAccessibility', bluetooth: 'needBluetooth', uinput: 'needUinput' }[current.need];
    if (need) lines.push(t(`hub.remote.${need}`, { name }));
    if (current.untyped) lines.push(t('hub.remote.untyped', { name, count: current.untyped }));
    if (view === 'trackpad' && !current.pointer) lines.push(t('hub.remote.noPointer', { name }));
    if (view === 'keyboard' && !current.text) lines.push(t('hub.remote.noText', { name }));
    return lines.join(' ');
  }

  function render() {
    if (!device) return;
    const name = shownName(device.name);
    const current = session();
    const live = current?.state === 'open' || current?.state === 'opening';
    if (open() && asked === device.id) sender.start(device.id);
    else if (sender.target() && !open()) {
      sender.stop();
      trackpad.release();
    }
    const controlling = state?.services?.remote?.controllers?.some((entry) => entry.id === device.id);
    controls.hidden = !controlling;
    stop.textContent = t('hub.remote.stop', { name });
    status.textContent = statusText(name);
    status.hidden = !status.textContent;
    note.textContent = noteText(name);
    note.hidden = !note.textContent;
    connect.textContent = t('hub.remote.connect');
    connect.hidden = live && asked === device.id || device.relation === 'stranger' || !device.online;
    VIEWS.forEach((entry, i) => {
      tabButtons[i].textContent = t(entry === 'remote' ? 'hub.remote.title' : `hub.remote.${entry}`);
      tabButtons[i].setAttribute('aria-selected', String(entry === view));
      panes[entry].hidden = entry !== view;
      panes[entry].inert = !sender.target();
    });
    tabs.setAttribute('aria-label', t('hub.remote.title'));
    for (const [el, key, sign] of named) {
      el.textContent = sign ?? t(`hub.remote.${key}`);
      el.setAttribute('aria-label', t(`hub.remote.${key}`));
    }
    surface.setAttribute('aria-label', t('hub.remote.trackpad'));
    padHint.textContent = t('hub.remote.padHint');
    capture.textContent = t('hub.remote.capture');
    field.placeholder = t('hub.remote.typeHere');
    field.setAttribute('aria-label', t('hub.remote.typeHere'));
    typeHint.textContent = t('hub.remote.typeHint');
    renderController();
    const polling = view === 'gamepad' && Boolean(sender.target()) && current.gamepad;
    if (polling && !frame) poll();
    else if (!polling && (frame || controller)) dropController();
  }

  connect.addEventListener('click', () => {
    api.say('');
    asked = device.id;
    post('open', { id: asked, use: view === 'gamepad' ? 'gamepad' : 'remote' });
    render();
  });
  stop.addEventListener('click', () => post('stop', { id: device.id }));
  // Leaving the window ends the session.
  window.addEventListener('blur', close);
  window.addEventListener('pagehide', close);
  window.addEventListener('focus', render);
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'hidden') close();
  });

  return {
    update(nextDevice, nextState) {
      if (nextDevice.id !== device?.id) {
        close();
        field.value = '';
      }
      device = nextDevice;
      state = nextState;
      if (box.parentNode !== root) root.replaceChildren(box);
      render();
    },
    leave() {
      close();
      device = null;
      field.value = '';
      box.remove();
    },
  };
}
