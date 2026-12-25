// The "Sound & camera" tab: use another device's speaker, microphone or camera. The sound and the
// pictures are all in the host: this page asks for neither. Names are set with textContent only.

import { t } from '../i18n.js';
import { setGhost } from '../ghost.js';
import { shownName } from './hub-model.js';

const WORDS = {
  speaker: ['hub.av.speaker', 'hub.av.speakerHint'],
  mic: ['hub.av.mic', 'hub.av.micHint'],
  camera: ['hub.av.camera', 'hub.av.cameraHint'],
};
const MODES = Object.keys(WORDS);
const WHY = {
  unavailable: 'hub.av.unavailable', permission: 'hub.av.declined', declined: 'hub.av.declined',
  full: 'hub.av.full', unpaired: 'hub.av.pairFirst',
};

// Which choices are shown for a device, and why the others are not. A computer never lends its
// microphone or camera. What is already in use stays shown, so that it can be stopped.
export function avChoices(device, sessions = []) {
  const used = sessions.filter((s) => s.id === device?.id && s.state !== 'closed').map((s) => s.mode);
  let offered = MODES;
  let reason = '';
  if (device?.relation !== 'own' && device?.relation !== 'friend') [offered, reason] = [[], 'hub.av.pairFirst'];
  else if (!device.online) [offered, reason] = [[], 'hub.av.offline'];
  else if (device.type !== 'phone') [offered, reason] = [['speaker'], 'hub.av.computerOnly'];
  return { modes: MODES.filter((m) => offered.includes(m) || used.includes(m)), reason };
}

// The session a card is about: the live one, else one that ended with a reason not yet put away.
export function avSession(sessions, id, mode, seen = new Set()) {
  const mine = (sessions ?? []).filter((s) => s.id === id && s.mode === mode);
  return mine.find((s) => s.state !== 'closed')
    ?? mine.find((s) => s.why && !seen.has(s.channel)) ?? null;
}

function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text !== undefined) el.textContent = text;
  return el;
}

// Written only when it changes, so that a live region says it once.
function write(el, text) {
  if (el.textContent !== text) el.textContent = text;
}

function check(label, onChange, role) {
  const box = element('input');
  box.type = 'checkbox';
  if (role) box.role = role;
  box.addEventListener('change', () => onChange(box.checked));
  const text = element('span');
  const row = element('label', 'hubSwitch');
  row.append(box, text);
  return { row, box, set: (on) => { box.checked = on; write(text, t(label)); } };
}

// Mute, and the volume of what is heard. `send(name, body)` acts on the session's channel.
function sound(send) {
  const row = element('div', 'avRow');
  const mute = element('button', 'hubButton');
  mute.type = 'button';
  const volume = element('input', 'avVolume');
  volume.type = 'range';
  volume.min = 0;
  volume.max = 100;
  let muted = false;
  mute.addEventListener('click', () => send('mute', { on: !muted }));
  volume.addEventListener('change', () => send('volume', { level: Number(volume.value) }));
  row.append(mute, volume);
  return {
    row,
    set(session, hasVolume) {
      muted = session.muted;
      write(mute, t(muted ? 'hub.av.unmute' : 'hub.av.mute'));
      mute.setAttribute('aria-pressed', String(muted));
      volume.hidden = !hasVolume;
      volume.setAttribute('aria-label', t('hub.av.volume'));
      if (document.activeElement !== volume) volume.value = session.volume;
    },
  };
}

// `api` is { post(path, body), say(text) }. Returns { update(device, state), leave() }.
export function mountAv(root, api, device) {
  const seen = new Set();
  let current = device;
  let state = null;

  const post = (name, body) => {
    api.say('');
    return api.post(`av/${name}`, body).catch((error) => {
      api.say(error.message || t('hub.failed'));
      render(); // a switch shows again what is true
    });
  };

  function card(mode) {
    let session = null;
    const [title, hint] = WORDS[mode];
    const send = (name, body) => post(name, { channel: session?.channel, ...body });
    const box = element('section', 'avCard');
    const power = check(title, (on) => {
      if (on) {
        if (session) seen.add(session.channel);
        post('start', { id: current.id, mode });
      } else {
        send('stop', {});
      }
    }, 'switch');
    const about = element('p', 'avHint');
    const wait = element('div', 'avRow');
    const ghost = element('span', 'gdGhost avGhost');
    wait.append(ghost);
    const note = element('p', 'avNote');
    note.setAttribute('role', 'status');
    const on = element('div', 'avCard-on');
    const controls = sound(send);
    on.append(controls.row);
    const all = mode === 'speaker' && check('hub.av.all', (value) => send('all', { on: value }));
    if (all) on.append(all.row);
    let torch = null;
    let facing = null;
    if (mode === 'camera') {
      facing = element('button', 'hubButton');
      facing.type = 'button';
      facing.addEventListener('click', () => send('camera', {
        facing: session.facing === 'front' ? 'back' : 'front', torch: session.torch,
      }));
      torch = check('hub.av.torch', (value) => send('camera', { facing: session.facing, torch: value }));
      on.append(facing, torch.row);
    }
    box.append(power.row, about, wait, note, on);

    function update() {
      const sessions = state?.services?.av?.sessions;
      session = avSession(sessions, current.id, mode, seen);
      const open = session?.state === 'open';
      const opening = session?.state === 'opening';
      const name = shownName(current.name);
      power.set(open || opening);
      write(about, t(hint));
      wait.hidden = !opening;
      if (opening) setGhost(ghost, 'listening');
      let words = '';
      if (opening) words = t('hub.av.allow', { name });
      else if (session?.state === 'closed') words = t(WHY[session.why] ?? 'hub.av.ended');
      else if (open && mode === 'camera') words = t('hub.av.choose', { name: shownName(session.name) });
      write(note, words);
      on.hidden = !open;
      if (!open) return;
      controls.set(session, mode === 'speaker');
      if (all) all.set(session.all);
      if (facing) {
        write(facing, t(session.facing === 'front' ? 'hub.av.useBack' : 'hub.av.useFront'));
        torch.set(session.torch);
      }
    }
    return { box, update };
  }

  // What this device plays on this computer.
  function incoming() {
    let session = null;
    const send = (name, body) => post(name, { channel: session?.channel, ...body });
    const box = element('section', 'avCard');
    const words = element('p');
    const controls = sound(send);
    const stop = element('button', 'hubButton');
    stop.type = 'button';
    stop.addEventListener('click', () => send('stop', {}));
    box.append(words, controls.row, stop);
    function update(next) {
      session = next;
      write(words, t('hub.av.playing', { name: shownName(next.name) }));
      controls.set(next, true);
      write(stop, t('hub.av.stop'));
    }
    return { box, update };
  }

  const cards = Object.fromEntries(MODES.map((mode) => [mode, card(mode)]));
  const players = new Map();
  const reason = element('p', 'avHint');
  const list = element('div', 'av');
  list.append(...MODES.map((mode) => cards[mode].box), reason);
  root.replaceChildren(list);

  function render() {
    const service = state?.services?.av;
    if (!service) return;
    const choices = avChoices(current, service.sessions);
    for (const mode of MODES) {
      cards[mode].box.hidden = !choices.modes.includes(mode);
      cards[mode].update();
    }
    write(reason, choices.reason ? t(choices.reason) : '');
    const playing = service.playing.filter((s) => s.id === current.id);
    for (const [channel, player] of players) {
      if (playing.some((s) => s.channel === channel)) continue;
      player.box.remove();
      players.delete(channel);
    }
    for (const session of playing) {
      if (!players.has(session.channel)) {
        players.set(session.channel, incoming());
        list.append(players.get(session.channel).box);
      }
      players.get(session.channel).update(session);
    }
  }

  return {
    update(next, nextState) {
      // The panel is shared by the tabs and the devices.
      if (list.parentNode !== root) root.replaceChildren(list);
      current = next;
      state = nextState;
      render();
    },
    leave() {
      list.remove();
    },
  };
}
