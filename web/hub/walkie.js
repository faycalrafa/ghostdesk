// The walkie-talkie page. The sound is all in the host: this page asks for no microphone.
// Names and callsigns from other devices are set with textContent only.

import { t } from '../i18n.js';
import { setGhost } from '../ghost.js';
import { shownName } from './hub-model.js';
import { SCAN_MS, holdToTalk, radioState, timeLeft } from './walkie-model.js';

const NOTES = {
  unpaired: 'unpaired', kicked: 'kicked', full: 'full', declined: 'declined', permission: 'declined',
};
const BARS = 10;

function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text !== undefined) el.textContent = text;
  return el;
}

function button(className) {
  const el = element('button', className);
  el.type = 'button';
  return el;
}

// Written only when it changes, so that a live region says it once.
function write(el, text) {
  if (el.textContent !== text) el.textContent = text;
}

// Rebuilds a list only when what it shows has changed, and keeps the keyboard where it was.
function rebuild(list, signature, build) {
  if (list.dataset.shown === signature) return;
  list.dataset.shown = signature;
  const key = list.contains(document.activeElement) ? document.activeElement.dataset.key : '';
  list.replaceChildren(...build());
  if (key) list.querySelector(`[data-key="${CSS.escape(key)}"]`)?.focus();
}

// `api` is { post(path, body), say(text) }. Returns { update(state), leave() }.
export function mountWalkie(root, api) {
  let state = null;
  let shown = false;
  let scan = 0;
  let clock = 0;
  let since = 0;
  let channelId = '';

  const post = (name, body) => {
    api.say('');
    return api.post(`walkie/${name}`, body).catch((error) => api.say(error.message || t('hub.failed')));
  };
  const talk = holdToTalk((on) => post('talk', { on }));

  const box = element('div', 'radio');
  const screws = ['tl', 'tr', 'bl', 'br'].map((corner) => element('span', `radioScrew radioScrew-${corner}`));
  const hatch = element('div', 'radioHatch');
  for (let i = 0; i < 24; i += 1) hatch.append(element('span'));
  for (const el of [...screws, hatch]) el.setAttribute('aria-hidden', 'true');

  const head = element('div', 'radioHead');
  const title = element('h2');
  title.id = 'walkieTitle';
  title.tabIndex = -1;
  const onSwitch = element('input', 'radioSwitch');
  onSwitch.type = 'checkbox';
  onSwitch.role = 'switch';
  onSwitch.setAttribute('aria-labelledby', title.id);
  onSwitch.addEventListener('change', () => post('on', { on: onSwitch.checked }).then(render));
  head.append(title, onSwitch);

  const ghost = element('span', 'gdGhost radioGhost');
  const note = element('p', 'radioNote');
  note.setAttribute('role', 'status');

  const off = element('p', 'radioCentre');

  const lobby = element('div', 'radioPart');
  const reachTitle = element('h3');
  const none = element('p', 'radioMuted');
  const reach = element('ul', 'radioList');
  const openTitle = element('h3');
  const form = element('form', 'radioForm');
  const name = element('input', 'radioInput');
  name.maxLength = 24;
  name.required = true;
  name.autocomplete = 'off';
  const create = element('button', 'hubButton hubPrimary');
  create.type = 'submit';
  form.append(name, create);
  form.addEventListener('submit', (event) => {
    event.preventDefault();
    if (name.value.trim()) post('create', { name: name.value.trim() });
  });
  lobby.append(reachTitle, none, reach, openTitle, form);

  const inside = element('div', 'radioPart');
  const readout = element('div', 'radioReadout');
  const channelName = element('strong');
  channelName.dir = 'auto';
  const callsign = element('span');
  const count = element('span');
  readout.append(channelName, callsign, count);
  const joining = element('p', 'radioCentre');
  const deck = element('div', 'radioDeck');
  const key = button('radioKey');
  const keyLabel = element('span');
  key.append(keyLabel);
  const words = element('p', 'radioState');
  words.setAttribute('role', 'status');
  const left = element('p', 'radioMuted');
  const level = element('div', 'radioLevel');
  for (let i = 0; i < BARS; i += 1) level.append(element('span'));
  level.setAttribute('aria-hidden', 'true');
  deck.append(key, words, left, level);
  const membersTitle = element('h3');
  const members = element('ul', 'radioList');
  const invite = element('details', 'radioInvite');
  const inviteTitle = element('summary', 'hubButton');
  const invitees = element('ul', 'radioList');
  invite.append(inviteTitle, invitees);
  const leaveChannel = button('hubButton');
  leaveChannel.addEventListener('click', () => post('leave', {}));
  inside.append(readout, joining, deck, membersTitle, members, invite, leaveChannel);

  box.append(...screws, head, hatch, ghost, off, note, lobby, inside);
  root.replaceChildren(box);

  function down(source) {
    talk.press(source);
    render();
  }
  function up(source) {
    talk.release(source);
    render();
  }
  function letGo() {
    if (!talk.held) return;
    talk.releaseAll();
    render();
  }

  key.addEventListener('pointerdown', (event) => {
    if (event.button !== 0) return;
    key.setPointerCapture(event.pointerId);
    down('pointer');
  });
  for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) {
    key.addEventListener(type, () => up('pointer'));
  }
  key.addEventListener('contextmenu', (event) => event.preventDefault()); // a long press of a finger
  // A screen reader only clicks: the first click starts the talk, the next one ends it.
  key.addEventListener('click', (event) => {
    if (event.detail !== 0) return;
    if (talk.has('click')) up('click');
    else down('click');
  });
  key.addEventListener('blur', letGo);
  window.addEventListener('blur', letGo);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) letGo();
  });
  window.addEventListener('pagehide', () => {
    if (!talk.held) return;
    talk.releaseAll();
    // The page is going away: this one outlives it, and does not wait for the queue.
    fetch('/api/hub/walkie/talk', {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{"on":false}', keepalive: true,
    }).catch(() => {});
  });
  document.addEventListener('keydown', (event) => {
    if (event.code !== 'Space' || !shown || deck.hidden || inside.hidden) return;
    if (event.ctrlKey || event.altKey || event.metaKey) return;
    const other = event.target instanceof Element && event.target !== key
      && event.target.closest('input, textarea, select, button, summary, a, dialog');
    if (other || document.querySelector('dialog[open]')) return;
    event.preventDefault();
    if (!event.repeat) down('space');
  });
  document.addEventListener('keyup', (event) => {
    if (event.code !== 'Space' || !talk.has('space')) return;
    event.preventDefault();
    up('space');
  });

  // The host looks for channels only while this page asks it to.
  function look(wanted) {
    if (wanted && !scan) {
      const ask = () => api.post('walkie/scan', {}).catch(() => {});
      ask();
      scan = setInterval(ask, SCAN_MS);
    } else if (!wanted && scan) {
      clearInterval(scan);
      scan = 0;
    }
  }

  function channelRow(found) {
    const item = element('li');
    const text = element('div');
    const label = element('strong', '', shownName(found.name));
    label.dir = 'auto';
    text.append(label, element('small', '', [t('hub.walkie.owner', { name: shownName(found.owner) }),
      t('hub.walkie.count', { count: found.count })].join(' · ')));
    const join = button('hubButton');
    join.textContent = t('hub.walkie.join');
    join.dataset.key = `${found.device} ${found.channel}`;
    join.addEventListener('click', () => post('join', { device: found.device, channel: found.channel }));
    item.append(text, join);
    return item;
  }

  function inviteRow(device) {
    const item = element('li');
    const ask = button('hubButton');
    ask.textContent = shownName(device.name);
    ask.dataset.key = device.id;
    ask.addEventListener('click', () => post('invite', { device: device.id }));
    item.append(ask);
    return item;
  }

  function renderChannel(walkie, radio) {
    const channel = walkie.channel;
    const joined = radio.view === 'channel';
    write(channelName, shownName(channel.name));
    write(callsign, t('hub.walkie.callsign', { callsign: shownName(radio.callsign ?? walkie.callsign) }));
    write(count, joined ? t('hub.walkie.count', { count: radio.members.length }) : '');
    joining.hidden = joined;
    write(joining, t('hub.walkie.joining'));
    for (const el of [deck, membersTitle, members, invite]) el.hidden = !joined;
    write(leaveChannel, t('hub.walkie.leave'));
    if (!joined) return;
    key.dataset.state = radio.key;
    key.setAttribute('aria-pressed', String(talk.held));
    write(keyLabel, t('hub.walkie.key'));
    write(words, t(`hub.walkie.${radio.key}`, { callsign: shownName(radio.speaker) }));
    if (radio.key === 'air') {
      since ||= performance.now();
      clock ||= setInterval(render, 500);
      write(left, t('hub.walkie.left', { seconds: timeLeft(since, performance.now()) }));
    } else {
      clearInterval(clock);
      clock = 0;
      since = 0;
      write(left, '');
    }
    const lit = radio.key === 'air' || radio.key === 'receiving' || radio.key === 'busy'
      ? Math.ceil((radio.level / 100) * BARS) : 0;
    [...level.children].forEach((bar, i) => bar.classList.toggle('lit', i < lit));
    write(membersTitle, t('hub.walkie.members'));
    rebuild(members, JSON.stringify([radio.members, t('hub.walkie.you', { callsign: '' })]), () => radio.members.map((m) => {
      const item = element('li', '', m.you
        ? t('hub.walkie.you', { callsign: shownName(m.callsign) }) : shownName(m.callsign));
      item.dir = 'auto';
      return item;
    }));
    write(inviteTitle, t('hub.walkie.invite'));
    const known = (state.devices ?? []).filter((d) => d.online && (d.relation === 'own' || d.relation === 'friend'));
    rebuild(invitees, JSON.stringify([known.map((d) => [d.id, d.name]), t('hub.walkie.nobody')]),
      () => (known.length ? known.map(inviteRow) : [element('li', 'radioMuted', t('hub.walkie.nobody'))]));
  }

  function render() {
    const walkie = state?.services?.walkie;
    if (!shown || !walkie) return;
    const radio = radioState(walkie, talk.held);
    write(title, t('hub.walkie.title'));
    onSwitch.checked = Boolean(walkie.on);
    off.hidden = radio.view !== 'off';
    write(off, t('hub.walkie.off'));
    lobby.hidden = radio.view !== 'lobby';
    inside.hidden = radio.view !== 'joining' && radio.view !== 'channel';
    look(radio.view === 'lobby');
    write(note, radio.note && radio.note !== 'busy' && radio.note !== 'wait'
      ? t(`hub.walkie.${NOTES[radio.note] ?? 'ended'}`) : '');

    const id = walkie.channel?.id ?? '';
    if (id !== channelId) {
      channelId = id;
      invite.open = false;
      name.value = '';
    }
    if (inside.hidden) {
      talk.releaseAll();
      clearInterval(clock);
      clock = 0;
      since = 0;
    } else {
      renderChannel(walkie, radio);
    }

    const channels = walkie.channels ?? [];
    let mood = 'calm';
    if (radio.view === 'off') mood = 'sleep';
    else if (radio.view === 'lobby' && !channels.length) mood = 'searching';
    else if (radio.key === 'air') mood = 'talking';
    else if (radio.key === 'receiving' || radio.key === 'busy') mood = 'listening';
    setGhost(ghost, mood);
    if (radio.view !== 'lobby') return;
    write(reachTitle, t('hub.walkie.reach'));
    none.hidden = channels.length > 0;
    write(none, t('hub.walkie.none'));
    rebuild(reach, JSON.stringify([channels, t('hub.walkie.join')]), () => channels.map(channelRow));
    write(openTitle, t('hub.walkie.open'));
    write(create, t('hub.walkie.open'));
    name.placeholder = t('hub.walkie.name');
    name.setAttribute('aria-label', t('hub.walkie.name'));
  }

  return {
    update(next) {
      state = next;
      shown = true;
      render();
    },
    leave() {
      shown = false;
      talk.releaseAll();
      look(false);
      clearInterval(clock);
      clock = 0;
      since = 0;
    },
  };
}
