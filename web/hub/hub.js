// The local hub page: the device list, one device, and the requests that wait for an answer.
// Everything that comes from another device is set with textContent only.

import { applyDomI18n, initLanguage, onLanguageChange, t } from '../i18n.js';
import { setGhost } from '../ghost.js';
import { mountChat } from './chat.js';
import { mountRemote } from './remote.js';
import { mountWalkie } from './walkie.js';
import { mountFolders } from './folders.js';
import { mountShares } from './shares.js';
import { mountAv } from './av.js';
import { mountLink } from './link.js';
import { mountCast, mountCastBar } from './cast.js';
import { routeKey } from './link-model.js';
import { unreadTotal, withThreads } from './chat-model.js';
import { hubPost, hubState } from './hub-api.js';
import { deviceActions, shownName, sortDevices } from './hub-model.js';

// The tabs of a device: { id, label: i18n key, render(panel, device, state), leave() }. Each feature
// adds its line. With `service`, the tab is shown only while the host offers that service.
let chat = null;
let remote = null;
let folders = null;
let av = null;
let cast = null;
const say = (text) => { $('message').textContent = text; };
const HUB_TABS = [
  {
    id: 'remote',
    label: 'hub.remote.title',
    render(panel, device, state) {
      remote ??= mountRemote(panel, { post: hubPost, say }, device);
      remote.update(device, state);
    },
    leave: () => remote?.leave(),
  },
  {
    id: 'chat',
    label: 'hub.chat.title',
    render(panel, device, state) {
      chat ??= mountChat(panel, { post: hubPost, say });
      chat.update(device, state);
    },
    leave: () => chat?.leave(),
  },
  {
    id: 'folders',
    label: 'hub.folders.title',
    render(panel, device, state) {
      folders ??= mountFolders(panel, { post: hubPost, say });
      folders.update(device, state);
    },
    leave: () => folders?.leave(),
  },
  {
    id: 'av',
    label: 'hub.av.title',
    service: 'av',
    render(panel, device, state) {
      av ??= mountAv(panel, { post: hubPost, say }, device);
      av.update(device, state);
    },
    leave: () => av?.leave(),
  },
  {
    id: 'cast',
    label: 'hub.cast.title',
    service: 'cast',
    render(panel, device, state) {
      cast ??= mountCast(panel, { post: hubPost, say }, device);
      cast.update(device, state);
    },
    leave: () => cast?.leave(),
  },
];
const SERVICES = ['chat', 'remote', 'walkie', 'folder', 'av', 'cast'];
let link = null;
let castBar = null;
const SETTLE_MS = 500; // a request that has just appeared takes no click

const $ = (id) => document.getElementById(id);

let walkie = null;
let shares = null;
let state = null;
let problem = null; // 'offline' or 'forbidden'
let tab = '';
let shownTab = null;
let promptId = '';
let promptAt = 0;

function chosenId() {
  return new URLSearchParams(location.hash.slice(1)).get('device') || '';
}

function walkieChosen() {
  return new URLSearchParams(location.hash.slice(1)).has('walkie');
}

function sharesChosen() {
  return new URLSearchParams(location.hash.slice(1)).has('shares');
}

// An entry above the list takes the place of a device.
function entryChosen() {
  return walkieChosen() || sharesChosen();
}

function element(tag, className, text) {
  const el = document.createElement(tag);
  if (className) el.className = className;
  if (text !== undefined) el.textContent = text;
  return el;
}

function about(device) {
  return [t(`hub.${device.relation}`), t(device.form === 'tv' ? 'hub.tv' : device.type === 'phone' ? 'hub.phone' : 'hub.computer'),
    t(device.online ? 'hub.online' : 'hub.offline'), routeKey(device) && t(routeKey(device))]
    .filter(Boolean).join(' · ');
}

// Rebuilds a part only when what it shows has changed, and keeps the keyboard where it was.
function rebuild(container, signature, build) {
  if (container.dataset.shown === signature) return;
  container.dataset.shown = signature;
  const key = container.contains(document.activeElement) ? document.activeElement.dataset.key : '';
  container.replaceChildren(...build());
  if (key) container.querySelector(`[data-key="${CSS.escape(key)}"]`)?.focus();
}

async function send(path, body, done) {
  $('message').textContent = '';
  try {
    await hubPost(path, body);
    if (done) $('message').textContent = t(done);
  } catch (error) {
    $('message').textContent = error.message || t('hub.failed');
    $('actions').dataset.shown = ''; // a switch shows again what is true
    render();
  }
}

function renderNotice() {
  $('notice').hidden = !problem;
  if (!problem) return;
  setGhost($('noticeGhost'), 'offline');
  $('noticeText').textContent = t(problem === 'forbidden' ? 'hub.reopen' : 'hub.lost');
}

function renderList(devices) {
  const chosen = chosenId();
  const threads = state?.services?.chat?.threads ?? [];
  const unread = new Map(threads.filter((th) => !th.blocked && th.unread).map((th) => [th.id, th.unread]));
  const total = unreadTotal(threads);
  document.title = total ? `(${total}) GhostDesk` : 'GhostDesk';
  const signature = JSON.stringify([devices, chosen, [...unread], t('hub.online'), t('hub.own')]);
  rebuild($('devices'), signature, () => devices.map((d) => {
    const button = element('button', 'hubDevice');
    button.type = 'button';
    button.dataset.key = d.id;
    if (d.id === chosen) button.setAttribute('aria-current', 'true');
    button.append(element('span', '', shownName(d.name)), element('small', '', about({ ...d, route: '' })));
    if (routeKey(d)) button.append(element('em', 'hubRoute', t(routeKey(d))));
    if (unread.has(d.id)) {
      button.append(element('strong', 'chatBadge', t('hub.chat.unread', { count: unread.get(d.id) })));
    }
    button.addEventListener('click', () => {
      location.hash = `device=${encodeURIComponent(d.id)}`;
      $('deviceName').focus();
    });
    const item = element('li');
    item.append(button);
    return item;
  }));
  $('empty').hidden = !state || devices.length > 0;
  if (!$('empty').hidden) setGhost($('emptyGhost'), 'searching');
}

function actionControl(action, device) {
  if (action === 'friend-remote') {
    const label = element('label', 'hubSwitch');
    const box = element('input');
    box.type = 'checkbox';
    box.checked = Boolean(device.remote);
    box.dataset.key = action;
    box.addEventListener('change', () => send('friend', { id: device.id, op: 'remote', on: box.checked }));
    label.append(box, element('span', '', t('hub.letControl')));
    return label;
  }
  const ask = action === 'friend-ask';
  const button = element('button', 'hubButton', t(ask ? 'hub.addFriend' : 'hub.endFriend'));
  button.type = 'button';
  button.dataset.key = action;
  button.addEventListener('click', () => send('friend', { id: device.id, op: ask ? 'ask' : 'end' }, ask ? 'hub.asked' : ''));
  return button;
}

function renderTabs(device) {
  const tabs = HUB_TABS.filter((entry) => !entry.service || state?.services?.[entry.service]);
  $('tabs').hidden = tabs.length === 0;
  const current = tabs.find((entry) => entry.id === tab) || tabs[0];
  rebuild($('tabs'), JSON.stringify([current?.id, tabs.map((entry) => t(entry.label))]), () => tabs.map((entry) => {
    const button = element('button', 'hubButton', t(entry.label));
    button.type = 'button';
    button.role = 'tab';
    button.dataset.key = entry.id;
    button.setAttribute('aria-selected', String(entry === current));
    button.addEventListener('click', () => {
      tab = entry.id;
      render();
    });
    return button;
  }));
  if (shownTab !== current) shownTab?.leave?.();
  shownTab = current;
  current?.render($('panel'), device, state);
}

// The walkie-talkie has its entry above the list, and takes the place of a device.
function renderWalkie() {
  const service = state?.services?.walkie;
  const open = Boolean(service) && walkieChosen();
  const entry = $('walkieEntry');
  entry.hidden = !service;
  if (service) {
    const status = service.channel ? shownName(service.channel.name)
      : t(service.on ? 'hub.walkie.entryOn' : 'hub.walkie.entryOff');
    rebuild(entry, JSON.stringify([t('hub.walkie.title'), status]),
      () => [element('span', '', t('hub.walkie.title')), element('small', '', status)]);
  }
  if (open) entry.setAttribute('aria-current', 'true');
  else entry.removeAttribute('aria-current');
  $('walkie').hidden = !open;
  if (open) {
    walkie ??= mountWalkie($('walkie'), { post: hubPost, say });
    walkie.update(state);
  } else {
    walkie?.leave();
  }
}

// "Shared by me" has its entry there too.
function renderShares() {
  const service = state?.services?.folder;
  const open = Boolean(service) && sharesChosen();
  const entry = $('sharesEntry');
  entry.hidden = !service;
  if (service) {
    const status = t('hub.folders.count', { count: service.shares.length });
    rebuild(entry, JSON.stringify([t('hub.folders.mine'), status]),
      () => [element('span', '', t('hub.folders.mine')), element('small', '', status)]);
  }
  if (open) entry.setAttribute('aria-current', 'true');
  else entry.removeAttribute('aria-current');
  $('shares').hidden = !open;
  if (open) {
    shares ??= mountShares($('shares'), { post: hubPost, say });
    shares.update(state);
  }
  let heading = walkieChosen() ? 'walkieTitle' : 'deviceName';
  if (open) heading = 'sharesTitle';
  $('detail').setAttribute('aria-labelledby', heading);
}

function renderDevice(devices) {
  const id = chosenId();
  const device = devices.find((d) => d.id === id);
  $('layout').classList.toggle('chosen', Boolean(id) || entryChosen());
  $('choose').hidden = Boolean(device) || entryChosen();
  $('choose').textContent = t(id && state ? 'hub.gone' : 'hub.choose');
  $('device').hidden = !device;
  if (!device) {
    shownTab?.leave?.();
    shownTab = null;
    return;
  }
  $('deviceName').textContent = shownName(device.name);
  $('deviceInfo').textContent = [about(device), device.code && t('hub.code', { code: device.code })]
    .filter(Boolean).join(' · ');
  renderTabs(device);
  const actions = deviceActions(device);
  rebuild($('actions'), JSON.stringify([device.id, actions, device.remote, t('hub.letControl')]),
    () => actions.map((action) => actionControl(action, device)));
}

function renderPrompt() {
  const dialog = $('prompt');
  const prompt = problem ? undefined : state?.prompts?.[0];
  if (!prompt) {
    promptId = '';
    if (dialog.open) dialog.close();
    return;
  }
  const service = SERVICES.includes(prompt.service) ? t(`hub.service.${prompt.service}`) : prompt.service;
  const name = shownName(prompt.name);
  if (prompt.service === 'friend') $('promptTitle').textContent = t('hub.promptFriend', { name });
  else if (prompt.service === 'link') $('promptTitle').textContent = t('hub.promptLink', { name });
  else if (prompt.service === 'screen') $('promptTitle').textContent = t('hub.promptScreen', { name });
  else $('promptTitle').textContent = t('hub.promptService', { service, name });
  $('refuse').textContent = t(prompt.service === 'chat' ? 'hub.chat.block' : 'hub.refuse');
  $('promptInfo').textContent = [shownName(prompt.user), t(`hub.${prompt.relation}`), t('hub.code', { code: prompt.code })]
    .filter(Boolean).join(' · ');
  if (prompt.id !== promptId) {
    promptId = prompt.id;
    promptAt = performance.now();
    if (!dialog.open) dialog.showModal();
    $('refuse').focus();
  }
}

function answer(accept) {
  if (!promptId || performance.now() - promptAt < SETTLE_MS) return;
  send('prompt', { id: promptId, accept });
}

function render() {
  const devices = sortDevices(withThreads(state?.devices, state?.services?.chat?.threads));
  $('self').textContent = state ? t('hub.self', { code: state.self.code, name: state.self.name }) : '';
  renderNotice();
  link ??= mountLink({ banner: $('linkBanner'), bluetooth: $('bluetooth') }, { post: hubPost, say });
  link.update(problem ? null : state);
  castBar ??= mountCastBar($('castBar'), { post: hubPost, say });
  castBar.update(problem ? null : state);
  renderList(devices);
  renderWalkie();
  renderShares();
  renderDevice(devices);
  renderPrompt();
}

$('allow').addEventListener('click', () => answer(true));
$('refuse').addEventListener('click', () => answer(false));
$('walkieEntry').addEventListener('click', () => {
  location.hash = 'walkie';
  $('walkieTitle')?.focus();
});
$('sharesEntry').addEventListener('click', () => {
  location.hash = 'shares';
  $('sharesTitle')?.focus();
});
$('back').addEventListener('click', () => { location.hash = ''; });
// A request is answered with a button; it does not go away with Escape.
$('prompt').addEventListener('cancel', (event) => event.preventDefault());
$('prompt').addEventListener('close', () => {
  if (promptId && !$('prompt').open) $('prompt').showModal();
});
window.addEventListener('hashchange', () => {
  tab = '';
  $('message').textContent = '';
  render();
});

onLanguageChange(() => {
  applyDomI18n();
  render();
});
initLanguage();
render();
hubState((update) => {
  problem = update.error || null;
  if (update.state) state = update.state;
  render();
});
