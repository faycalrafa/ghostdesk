/* On-screen controller: availability, the dock menu, play mode and what each touch sends. */
import { BUTTON_BITS, PRESETS, loadLayout, loadMapping, stickDirections } from './gamepad-model.js';
import { openGamepadEditor } from './gamepad-edit.js';
import { createPhysicalPad, showGamepadNotice } from './gamepad-physical.js';
import { createGamepadSender } from './gamepad-wire.js';
import { createGamepadView } from './gamepad-view.js';
import { t } from './i18n.js';

const PRESET_KEY = 'ghostdesk.gamepad.preset';
const PAD_TYPES = { xbox: 1, playstation: 2 };
const UDEV_COMMAND = 'echo \'KERNEL=="uinput", SUBSYSTEM=="misc", TAG+="uaccess", OPTIONS+="static_node=uinput"\' | sudo tee /etc/udev/rules.d/60-ghostdesk-uinput.rules && sudo modprobe uinput && sudo udevadm control --reload && sudo udevadm trigger --sysname-match=uinput';
const RIGHT_IDS = { up: 'rightUp', down: 'rightDown', left: 'rightLeft', right: 'rightRight' };

export function gamepadAvailability({ bridge, host }) {
  const hostCan = typeof host?.gamepad === 'object' && host.gamepad !== null || host?.platform === 'windows';
  if (bridge?.gamepadSupported?.() !== true || !hostCan) return { button: false };
  return { button: true, controllers: host.gamepad?.available === true, reason: host.gamepad?.reason ?? '' };
}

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

const CHECK = '<svg class="gpCheck" viewBox="0 0 16 16" aria-hidden="true"><path d="m3 8.5 3.25 3L13 4.5"/></svg>';

export function installGamepad({
  bridge, button, menu, layer, input, getHost, getSession, onMenuOpen, onMenuClose, onChange,
}) {
  let availability = { button: false };
  let preset = null; // null while turned off
  let mapping = null;
  let layout = null;
  let orientation = '';
  let sender = null;
  let editor = null;
  let editing = null; // the preset being edited
  let usingPhysical = false; // a physical controller replaces the on-screen one
  let turnedOff = false; // the user chose "Turn off" while a physical controller was in use
  let toldUnavailable = false;
  const keys = createKeyHolder(input);
  const sendSnapshot = (snapshot) => {
    if (preset === 'generic') keys.set(genericCodes(snapshot, mapping));
    else sender?.update(padState(snapshot));
  };
  const view = createGamepadView({
    layer,
    onPress: () => bridge?.vibrate?.(8),
    onInput: sendSnapshot,
  });
  const physical = createPhysicalPad({
    isActive: () => usingPhysical,
    isPaused: () => Boolean(editing) || !menu.hidden || covers.some(isOpen),
    onFirstPress: startPhysical,
    onInput: sendSnapshot,
    onLost() {
      turnedOff = false;
      toldUnavailable = false;
      if (!usingPhysical) return;
      usingPhysical = false;
      if (!editing) setActive(preset); // an open editor owns the layer; it does this when it closes
      if (isMenuOpen()) renderMenu();
      showGamepadNotice(t('gp.physicalLost'));
    },
  });
  window.__ghostdeskController = (message) => physical.receive(message);

  function startPhysical() {
    if (turnedOff || !availability.button) return;
    if (!preset && (!availability.controllers || getHost()?.platform === 'windows')) {
      if (!toldUnavailable) showGamepadNotice(t('gp.physicalChoose'));
      toldUnavailable = true;
      return;
    }
    showGamepadNotice('');
    usingPhysical = true;
    setActive(preset || lastPreset());
  }

  function releaseEverything() {
    view.releaseAll();
    physical.interrupt();
    keys.release();
    sender?.neutral();
  }

  function lastPreset() {
    try {
      const stored = localStorage.getItem(PRESET_KEY);
      if (PRESETS.includes(stored)) return stored;
    } catch {}
    return 'xbox';
  }

  const allowed = (name) => name === 'generic' ||
    (availability.controllers && getHost()?.platform !== 'windows');

  /* Connects the pad on the current session, now or once its reliable channel opens. */
  function connectPad() {
    const session = getSession();
    const channels = session?.gamepadChannels;
    if (editing || !PAD_TYPES[preset] || !channels) return;
    if (channels.channel.readyState !== 'open') {
      channels.channel.addEventListener('open', () => {
        if (session === getSession()) connectPad();
      }, { once: true });
      return;
    }
    session.gamepadSender ??= createGamepadSender(channels);
    sender = session.gamepadSender;
    sender.connect(PAD_TYPES[preset]);
  }

  function dropPad() {
    sender?.disconnect();
    sender = null;
  }

  function currentOrientation() {
    return layer.clientWidth < layer.clientHeight ? 'portrait' : 'landscape';
  }

  function draw() {
    orientation = currentOrientation();
    layout = loadLayout(preset, orientation);
    view.render(preset, layout, mapping);
  }

  function setActive(next) {
    releaseEverything();
    if (next !== preset) dropPad();
    const changed = next !== preset;
    preset = next;
    if (!preset) usingPhysical = false;
    const onScreen = Boolean(preset) && !usingPhysical;
    document.body.classList.toggle('gamepad-on', onScreen);
    button.setAttribute('aria-pressed', String(Boolean(preset)));
    layer.hidden = !onScreen;
    if (!onScreen) view.clear();
    if (preset) {
      mapping = loadMapping();
      if (onScreen) draw();
      if (changed) connectPad();
      try { localStorage.setItem(PRESET_KEY, preset); } catch {}
    }
    onChange?.();
  }

  function stopEditing() {
    editing = null;
    editor = null;
    document.body.classList.remove('gp-editing');
    setActive(preset);
    connectPad();
    button.focus({ preventScroll: true });
  }

  /* Layout editing: the controller is disconnected until Save or Cancel. */
  function startEditing(target) {
    if (editing || connecting()) return;
    releaseEverything();
    input.releaseAll?.();
    dropPad();
    if (document.getElementById('keyBar')?.hidden === false) document.getElementById('dockKeyboard')?.click();
    editing = target;
    mapping = loadMapping();
    document.body.classList.add('gp-editing');
    layer.hidden = false;
    editor = openGamepadEditor({
      layer,
      preset: target,
      getOrientation: currentOrientation,
      render(layout) {
        const all = Object.entries(layout).map(([id, value]) => [id, { ...value, visible: true }]);
        view.render(target, Object.fromEntries(all), mapping);
      },
      onClose: stopEditing,
    });
  }

  const isMenuOpen = () => !menu.hidden;

  function closeMenu() {
    if (menu.hidden) return;
    menu.hidden = true;
    button.setAttribute('aria-expanded', 'false');
    onMenuClose?.();
  }

  function item(label, { role = 'menuitem', attrs = {}, onSelect }) {
    const element = document.createElement('button');
    element.type = 'button';
    element.className = 'dockMoreItem';
    element.setAttribute('role', role);
    for (const [name, value] of Object.entries(attrs)) element.setAttribute(name, value);
    const text = document.createElement('span');
    text.className = 'dockMoreLabel';
    text.textContent = label;
    element.append(text);
    element.onclick = () => onSelect(element, text);
    return element;
  }

  function choose(next) {
    closeMenu();
    button.focus({ preventScroll: true });
    turnedOff = !next && physical.isConnected();
    if (next && physical.isConnected()) usingPhysical = true;
    setActive(next);
  }

  function divider() {
    const element = document.createElement('div');
    element.className = 'dockMoreDivider';
    element.setAttribute('role', 'separator');
    return element;
  }

  const connecting = () => document.getElementById('connection')?.hidden === false;

  /* The connection card covers the pad, so there is nothing to lay out yet. */
  function syncEdit() {
    const edit = menu.querySelector('[data-action="edit"]');
    const note = menu.querySelector('.gpEditNote');
    if (edit) edit.disabled = connecting();
    if (note) note.hidden = !connecting();
  }

  async function copyCommand(label) {
    try {
      await navigator.clipboard.writeText(UDEV_COMMAND);
    } catch {
      const field = document.createElement('textarea');
      field.value = UDEV_COMMAND;
      menu.append(field);
      field.select();
      const copied = document.execCommand?.('copy');
      field.remove();
      if (!copied) {
        label.textContent = t('gp.copyFailed');
        return;
      }
    }
    label.textContent = t('cc.copied');
  }

  function renderMenu() {
    const names = getHost()?.platform === 'windows' ? ['generic'] : PRESETS;
    const items = names.map((name) => {
      const element = item(t(`gp.${name}`), {
        role: 'menuitemradio',
        attrs: { 'data-preset': name, 'aria-checked': String(preset === name) },
        onSelect: () => choose(name),
      });
      element.disabled = !allowed(name);
      element.insertAdjacentHTML('beforeend', CHECK);
      return element;
    });
    if (getHost()?.platform !== 'windows' && !availability.controllers &&
        ['permission', 'missing'].includes(availability.reason)) {
      const note = document.createElement('p');
      note.className = 'gpNotice';
      note.textContent = t('gp.permission');
      const command = document.createElement('pre');
      command.className = 'gpCommand';
      command.textContent = UDEV_COMMAND;
      items.push(divider(), note, command, item(t('gp.copyCommand'), {
        attrs: { 'data-action': 'copy' },
        onSelect: (_, label) => copyCommand(label),
      }));
    }
    const edit = item(t('gp.edit'), {
      attrs: { 'data-action': 'edit' },
      onSelect: () => {
        const target = preset || (allowed(lastPreset()) ? lastPreset() : 'generic');
        closeMenu();
        startEditing(target);
      },
    });
    const editNote = document.createElement('p');
    editNote.className = 'gpNotice gpEditNote';
    editNote.textContent = t('gp.connectFirst');
    const actions = [edit, editNote];
    if (preset) {
      actions.push(item(t('gp.off'), { attrs: { 'data-action': 'off' }, onSelect: () => choose(null) }));
    }
    if (usingPhysical) {
      const note = document.createElement('p');
      note.className = 'gpNotice gpPhysicalNote';
      note.textContent = t('gp.physicalInUse');
      items.unshift(note);
    }
    items.push(divider());
    menu.replaceChildren(...items, ...actions);
    syncEdit();
  }

  const menuItems = () => [...menu.querySelectorAll('button:not([disabled]):not([hidden])')];

  function openMenu() {
    onMenuOpen?.();
    releaseEverything();
    renderMenu();
    menu.hidden = false;
    button.setAttribute('aria-expanded', 'true');
    const last = menu.querySelector(`[data-preset="${preset || lastPreset()}"]:not([disabled])`);
    (last || menuItems()[0])?.focus({ preventScroll: true });
  }

  button.onclick = (event) => {
    event.stopPropagation();
    if (isMenuOpen()) closeMenu();
    else openMenu();
  };
  menu.addEventListener('keydown', (event) => {
    const list = menuItems();
    const at = list.indexOf(document.activeElement);
    const next = {
      ArrowDown: (at + 1) % list.length,
      ArrowUp: (at <= 0 ? list.length : at) - 1,
      Home: 0,
      End: list.length - 1,
    }[event.key];
    if (next === undefined) return;
    event.preventDefault();
    event.stopPropagation();
    list[next]?.focus();
  });
  document.addEventListener('pointerdown', (event) => {
    if (!isMenuOpen() || menu.contains(event.target) || button.contains(event.target)) return;
    closeMenu();
  }, true);
  document.addEventListener('keydown', (event) => {
    if (event.key !== 'Escape' || !isMenuOpen()) return;
    event.preventDefault();
    closeMenu();
    button.focus({ preventScroll: true });
  });

  // Keeps the stage focused and stops long-press menus, selection and double-tap zoom.
  layer.addEventListener('touchstart', (event) => event.preventDefault(), { passive: false });
  layer.addEventListener('mousedown', (event) => event.preventDefault());
  layer.addEventListener('contextmenu', (event) => event.preventDefault());

  document.addEventListener('visibilitychange', releaseEverything);
  window.addEventListener('blur', releaseEverything);
  window.addEventListener('pagehide', releaseEverything);
  window.screen?.orientation?.addEventListener?.('change', releaseEverything);
  window.addEventListener('orientationchange', releaseEverything);
  window.addEventListener('resize', () => {
    closeMenu();
    if (editor) {
      editor.resize();
      return;
    }
    if (!preset || usingPhysical) return;
    if (currentOrientation() !== orientation) {
      releaseEverything();
      draw();
    } else {
      view.place(layout);
    }
  });
  // Panels, menus, the soft keyboard and the connection screen all cover the pad.
  const covers = ['panel', 'dockMoreMenu', 'keyBar', 'connection']
    .map((id) => document.getElementById(id)).filter(Boolean);
  const isOpen = (element) => (element.id === 'panel' ? element.open : !element.hidden);
  const observer = new MutationObserver((records) => {
    const opened = records.some(({ target }) => isOpen(target));
    if (opened && preset) releaseEverything();
    if (isMenuOpen()) syncEdit();
    // A panel or the connection screen takes over; checked late so a flicker is ignored.
    if (opened && editor) {
      setTimeout(() => {
        const taken = document.getElementById('panel')?.open ||
          document.getElementById('connection')?.hidden === false;
        if (taken) editor?.cancel();
      });
    }
  });
  for (const element of covers) observer.observe(element, { attributeFilter: ['open', 'hidden'] });
  document.getElementById('softKeyboard')?.addEventListener('focus', releaseEverything);

  // Control Center changed the Generic keys: let go of the old ones before relabelling.
  window.addEventListener('ghostdesk:gamepad-mapping', (event) => {
    releaseEverything();
    mapping = event.detail || loadMapping();
    if (preset === 'generic' && !editing && !usingPhysical) view.render(preset, layout, mapping);
  });

  // Android's Back button asks this first; false lets the app handle it.
  window.__ghostdeskBack = () => {
    if (editor) editor.cancel();
    else if (isMenuOpen()) closeMenu();
    else return false;
    return true;
  };

  return {
    isMenuOpen,
    closeMenu,
    releaseEverything,
    /* Call whenever the host status is loaded. */
    refresh() {
      availability = gamepadAvailability({ bridge, host: getHost() });
      button.hidden = !availability.button;
      if (editing && (!availability.button || !allowed(editing))) editor?.cancel();
      if (preset && (!availability.button || !allowed(preset))) setActive(null);
      if (isMenuOpen()) {
        if (availability.button) renderMenu();
        else closeMenu();
      }
    },
    /* Call for every new session: the old one's controller and keys are gone. */
    sessionStarted() {
      releaseEverything();
      dropPad();
      connectPad();
    },
    relocalize() {
      closeMenu();
      editor?.cancel();
      if (preset && !usingPhysical) draw();
    },
  };
}
