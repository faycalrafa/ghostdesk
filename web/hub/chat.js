// The chat tab of a device. Text from the other device reaches the page through DOM text only.

import { getLanguage, t } from '../i18n.js';
import { setGhost } from '../ghost.js';
import { COUNT_FROM, TEXT_MAX, groupByDay, linkParts } from './chat-model.js';
import { shownName } from './hub-model.js';

const AT_BOTTOM_PX = 8;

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

function bubble(message) {
  const item = element('div', message.out ? 'chatMsg chatOut' : 'chatMsg');
  const text = element('p', 'chatText');
  text.dir = 'auto';
  for (const part of linkParts(message.text)) {
    if (!part.href) {
      text.append(part.text);
      continue;
    }
    const link = element('a', '', part.text);
    link.rel = 'noreferrer noopener';
    link.target = '_blank';
    link.href = part.href;
    text.append(link);
  }
  item.append(text, element('small', 'chatMeta'));
  return item;
}

// `api` is { post(path, body), say(text) }. Returns { update(device, state), leave() }.
export function mountChat(root, api) {
  const box = element('div', 'chat');
  const menu = element('details', 'chatMenu');
  const more = element('summary', 'hubButton');
  const clear = button('hubButton');
  const block = button('hubButton');
  menu.append(more, clear, block);
  const log = element('div', 'chatLog');
  log.setAttribute('role', 'log');
  log.tabIndex = 0;
  const empty = element('div', 'hubEmpty');
  const ghost = element('span', 'gdGhost');
  const hello = element('p');
  empty.append(ghost, hello);
  const note = element('p', 'hubHint');
  const count = element('p', 'chatCount');
  const form = element('form', 'chatForm');
  const input = element('textarea', 'chatInput');
  input.rows = 2;
  const submit = element('button', 'hubButton hubPrimary');
  submit.type = 'submit';
  form.append(input, submit);
  box.append(menu, empty, log, note, form, count);

  const drafts = new Map();
  const nodes = new Map(); // message id -> its bubble, so that only what is new is announced
  let device = null;
  let state = null;
  let wanted = ''; // the thread this page has asked the host to open
  let shown = ''; // the thread in the log
  let askedAt;
  let sending = false;

  const chat = () => state?.services?.chat;
  const thread = () => chat()?.threads?.find((entry) => entry.id === device?.id);

  function post(action, body) {
    api.say('');
    return api.post(`chat/${action}`, body).then(() => true, (error) => {
      api.say(error.message || t('hub.failed'));
      return false;
    });
  }

  // Tells the host which thread is in front of the user; again after GhostDesk has forgotten it.
  function sync(again) {
    if (!device || document.visibilityState !== 'visible') return;
    const forgotten = !chat()?.open?.id && state?.version !== askedAt;
    if (!again && device.id === wanted && !forgotten) return;
    wanted = device.id;
    askedAt = state?.version;
    post('open', { id: wanted });
  }

  function close() {
    if (wanted) post('open', { id: '' });
    wanted = '';
  }

  function counter() {
    const length = [...input.value].length;
    count.hidden = length < COUNT_FROM;
    count.textContent = t('hub.chat.count', { count: length, max: TEXT_MAX });
    count.classList.toggle('chatOver', length > TEXT_MAX);
    submit.disabled = sending || length > TEXT_MAX || !input.value.trim() || Boolean(thread()?.blocked);
  }

  function renderLog() {
    const open = chat()?.open;
    const loaded = open?.id === device.id;
    if (!loaded && shown === device.id) return; // another window has the thread: keep what is here
    const follow = shown !== device.id || log.scrollHeight - log.scrollTop - log.clientHeight < AT_BOTTOM_PX;
    if (shown !== device.id) nodes.clear();
    shown = loaded ? device.id : '';
    const language = getLanguage();
    const day = new Intl.DateTimeFormat(language, { dateStyle: 'full' });
    const time = new Intl.DateTimeFormat(language, { timeStyle: 'short' });
    const wantedNodes = [];
    const keys = new Set();
    for (const group of groupByDay(loaded ? open.messages : [])) {
      const heading = nodes.get(`day ${group.day}`) || element('h3', 'chatDay');
      heading.textContent = day.format(group.at);
      nodes.set(`day ${group.day}`, heading);
      keys.add(`day ${group.day}`);
      wantedNodes.push(heading);
      for (const message of group.messages) {
        const key = `${message.out} ${message.id}`;
        const node = nodes.get(key) || bubble(message);
        const meta = [time.format(message.at)];
        if (message.out) {
          meta.push(message.state === 'delivered' ? `✓ ${t('hub.chat.delivered')}` : `◷ ${t('hub.chat.waiting')}`);
        }
        const line = meta.join(' · ');
        if (node.lastChild.textContent !== line) node.lastChild.textContent = line;
        nodes.set(key, node);
        keys.add(key);
        wantedNodes.push(node);
      }
    }
    for (const [key, node] of nodes) {
      if (keys.has(key)) continue;
      node.remove();
      nodes.delete(key);
    }
    wantedNodes.forEach((node, i) => {
      if (log.children[i] !== node) log.insertBefore(node, log.children[i] || null);
    });
    if (follow) log.scrollTop = log.scrollHeight;
  }

  function render() {
    const name = shownName(device.name);
    const blocked = Boolean(thread()?.blocked);
    more.textContent = t('hub.chat.more');
    clear.textContent = t('hub.chat.clear');
    block.textContent = t(blocked ? 'hub.chat.unblock' : 'hub.chat.block');
    log.setAttribute('aria-label', t('hub.chat.title'));
    input.placeholder = t('hub.chat.placeholder');
    input.setAttribute('aria-label', t('hub.chat.placeholder'));
    submit.textContent = t('hub.chat.send');
    const none = !thread()?.last;
    empty.hidden = !none;
    log.hidden = none;
    if (none) {
      setGhost(ghost, 'calm');
      hello.textContent = t('hub.chat.hello', { name });
    }
    note.textContent = blocked ? t('hub.chat.blocked') : device.online ? '' : t('hub.chat.later', { name });
    note.hidden = !note.textContent;
    input.disabled = blocked;
    counter();
    renderLog();
  }

  async function send() {
    const id = device?.id;
    const text = input.value;
    if (!id || submit.disabled || !text.trim()) return;
    sending = true;
    counter();
    const sent = await post('send', { id, text });
    sending = false;
    if (sent && device?.id === id && input.value === text) input.value = '';
    else if (sent && drafts.get(id) === text) drafts.delete(id);
    if (device) counter();
  }

  form.addEventListener('submit', (event) => {
    event.preventDefault();
    send();
  });
  input.addEventListener('input', counter);
  input.addEventListener('keydown', (event) => {
    if (event.key !== 'Enter' || event.shiftKey || event.isComposing) return;
    event.preventDefault();
    send();
  });
  clear.addEventListener('click', () => {
    menu.open = false;
    if (window.confirm(t('hub.chat.clearConfirm'))) post('clear', { id: device.id });
  });
  block.addEventListener('click', () => {
    menu.open = false;
    post(thread()?.blocked ? 'unblock' : 'block', { id: device.id });
  });
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'visible') sync(true);
    else close();
  });
  window.addEventListener('focus', () => sync(true));

  return {
    update(nextDevice, nextState) {
      if (nextDevice.id !== device?.id) {
        if (device) drafts.set(device.id, input.value);
        input.value = drafts.get(nextDevice.id) || '';
        menu.open = false;
      }
      device = nextDevice;
      state = nextState;
      if (box.parentNode !== root) root.replaceChildren(box);
      render();
      sync(false);
    },
    leave() {
      if (!device) return;
      drafts.set(device.id, input.value);
      device = null;
      shown = '';
      box.remove();
      close();
    },
  };
}
