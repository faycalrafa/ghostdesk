/* GhostDesk — host status, session and host controls shared by Control Center and the connection card */
import { api } from './api.js';
import { localizeError, onLanguageChange, t } from './i18n.js';
import { renderQualityMenus } from './quality-menus.js';
import { isQuality, loadQuality, saveQuality } from './quality.js';

const REPO_URL = 'https://github.com/faycalrafa/ghostdesk';
const MODES = [
  { id: 'open_physical', label: 'cc.modeOpen', desc: 'cc.modeOpenDesc' },
  { id: 'open_virtual_privacy', label: 'cc.modeOff', desc: 'cc.modeOffDesc' },
  { id: 'new_isolated', label: 'cc.modeNew', desc: 'cc.modeNewDesc' },
];

let lastStatus = null;
let signature = '';
let tokenRevealed = false;
let sessionFailed = false;
let hostFailed = false;
let unlockFailed = false;
let checking = false;
let checked = false;
const listeners = new Set();
let qualityMenus = null;
onLanguageChange(() => { qualityMenus = null; });

export function h(tag, attrs = {}, ...children) {
  const el = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (v === null || v === undefined || v === false) continue;
    if (k === 'class') el.className = v;
    else if (k === 'onclick' || k === 'onsubmit' || k === 'onchange') el[k] = v;
    else if (v === true) el.setAttribute(k, '');
    else el.setAttribute(k, String(v));
  }
  for (const c of children) {
    if (c === null || c === undefined || c === false) continue;
    el.append(typeof c === 'string' ? document.createTextNode(c) : c);
  }
  return el;
}

export function switchRow(label, checked, onToggle, { desc = '', key = '' } = {}) {
  const button = h('button', {
    type: 'button',
    class: 'ccSwitch',
    role: 'switch',
    'aria-checked': String(Boolean(checked)),
    'aria-label': label,
    'data-cc': key || null,
    onclick: () => {
      const next = button.getAttribute('aria-checked') !== 'true';
      button.setAttribute('aria-checked', String(next));
      onToggle(next);
    },
  });
  return h(
    'div',
    { class: 'ccRow' },
    h('div', { class: 'ccText' }, h('span', { class: 'ccLabel' }, label), desc ? h('span', { class: 'ccDesc' }, desc) : null),
    button,
  );
}

export function getStatus() {
  return lastStatus;
}

export function onStatusChange(fn) {
  listeners.add(fn);
  return () => listeners.delete(fn);
}

function notify() {
  signature = JSON.stringify(lastStatus);
  for (const fn of listeners) fn(lastStatus);
}

export async function fetchStatus() {
  try {
    const res = await fetch('/api/status', { cache: 'no-store' });
    if (res.ok) {
      lastStatus = await res.json();
      if (!lastStatus.screenLocked) unlockFailed = false;
      if (JSON.stringify(lastStatus) !== signature) notify();
    }
  } catch {}
  return lastStatus;
}

// Migration writes storage, so it runs only until a choice is stored.
// Migration needs the shown display's saved prefs, or a legacy Data Saver choice would be lost.
function savedQuality() {
  let savedPrefs = null;
  try {
    const stored = localStorage.getItem('ghostdesk.quality');
    if (isQuality(stored)) return stored;
    const [, route, routeId] = location.pathname.split('/');
    const id = route === 'display' && routeId
      ? decodeURIComponent(routeId)
      : localStorage.getItem('ghostdesk.lastDisplay');
    savedPrefs = JSON.parse(localStorage.getItem('ghostdesk.display.' + id) || 'null');
  } catch {}
  return loadQuality(savedPrefs);
}

async function switchMode(mode) {
  sessionFailed = false;
  try {
    const r = await api('/api/session/mode', 'POST', { mode });
    if (lastStatus) {
      lastStatus.sessionMode = r.mode || mode;
      lastStatus.isolatedRunning = Boolean(r.isolatedRunning);
      lastStatus.screenPower = r.screenPower || lastStatus.screenPower;
    }
  } catch {
    sessionFailed = true;
  }
  notify();
}

async function setScreenPower(on) {
  sessionFailed = false;
  try {
    const r = await api('/api/power/screen', 'POST', { on });
    if (lastStatus) lastStatus.screenPower = r.screenPower || (on ? 'on' : 'off');
  } catch {
    sessionFailed = true;
  }
  notify();
}

function segmented(items, selected, onSelect) {
  const wrap = h('div', { class: 'gdSegmented', role: 'group' });
  for (const item of items) {
    wrap.append(h(
      'button',
      {
        type: 'button',
        'aria-pressed': String(item.id === selected),
        'data-cc': 'seg-' + item.id,
        onclick: () => onSelect(item.id),
      },
      item.label,
    ));
  }
  return wrap;
}

function modeSegmented() {
  const wrap = segmented(
    MODES.map((m) => ({ id: m.id, label: t(m.label) })),
    lastStatus?.sessionMode || 'open_physical',
    switchMode,
  );
  wrap.setAttribute('aria-label', t('cc.mode'));
  return wrap;
}

export function buildUnlockBox(onUnlocked) {
  const errEl = h('div', { class: 'gdError', role: 'alert', hidden: !unlockFailed }, unlockFailed ? t('cc.unlockFailed') : null);
  const input = h('input', {
    class: 'gdInput',
    type: 'password',
    placeholder: t('cc.password'),
    autocomplete: 'current-password',
    'aria-label': t('cc.password'),
  });
  const btn = h('button', { class: 'gdBtnPrimary ccBtn', type: 'submit' }, t('cc.unlock'));
  const form = h(
    'form',
    {
      class: 'gdUnlockRow',
      onsubmit: async (ev) => {
        ev.preventDefault();
        const pw = input.value;
        input.value = '';
        if (!pw) return;
        btn.disabled = true;
        unlockFailed = false;
        errEl.hidden = true;
        try {
          await api('/api/session/unlock', 'POST', { password: pw });
          if (lastStatus) lastStatus.screenLocked = false;
          input.blur();
          notify();
          onUnlocked?.();
        } catch {
          unlockFailed = true;
          errEl.textContent = t('cc.unlockFailed');
          errEl.hidden = false;
          // This box may have been replaced during the request, and the other surface has its own.
          notify();
        } finally {
          btn.disabled = false;
        }
      },
    },
    input,
    btn,
  );
  return h(
    'div',
    { class: 'gdUnlockBox' },
    h('span', { class: 'ccLabel' }, t('cc.locked')),
    h('span', { class: 'ccDesc' }, t('cc.lockedDesc')),
    form,
    errEl,
  );
}

function failure(shown) {
  return shown ? h('div', { class: 'gdError', role: 'alert' }, t('cc.failed')) : null;
}

export function buildSessionSection() {
  const mode = MODES.find((m) => m.id === lastStatus?.sessionMode) || MODES[0];
  return [
    modeSegmented(),
    h('span', { class: 'ccDesc' }, t(mode.desc)),
    switchRow(t('cc.screen'), lastStatus?.screenPower !== 'off', setScreenPower, { desc: t('cc.screenDesc'), key: 'screen' }),
    lastStatus?.screenLocked ? buildUnlockBox() : null,
    lastStatus?.isolatedRunning
      ? h('button', { type: 'button', class: 'ccBtn ccWide', 'data-cc': 'endIsolated', onclick: () => switchMode('open_physical') }, t('cc.endIsolated'))
      : null,
    failure(sessionFailed),
  ].filter(Boolean);
}

async function updateCall(path, body) {
  hostFailed = false;
  try {
    const r = await api(path, 'POST', body);
    if (lastStatus && r?.update) lastStatus.update = r.update;
    return true;
  } catch {
    hostFailed = true;
    return false;
  }
}

async function checkForUpdates() {
  checking = true;
  notify();
  checked = await updateCall('/api/update/check', {});
  checking = false;
  notify();
}

function codeRow(code) {
  const copy = h('button', {
    type: 'button',
    class: 'ccBtn',
    'data-cc': 'copy',
    onclick: async () => {
      try {
        await navigator.clipboard.writeText(code);
        copy.textContent = t('cc.copied');
        setTimeout(() => { copy.textContent = t('cc.copy'); }, 1400);
      } catch {}
    },
  }, t('cc.copy'));
  return h(
    'div',
    { class: 'ccRow' },
    h('div', { class: 'ccText' },
      h('span', { class: 'ccLabel' }, t('cc.code')),
      h('span', { class: 'ccValue' }, tokenRevealed ? code : '••••••'),
    ),
    h('div', { class: 'ccActions' },
      h('button', {
        type: 'button',
        class: 'ccBtn',
        'data-cc': 'reveal',
        onclick: () => {
          tokenRevealed = !tokenRevealed;
          notify();
        },
      }, t(tokenRevealed ? 'cc.hide' : 'cc.show')),
      copy,
    ),
  );
}

function updateRows() {
  const upd = lastStatus?.update || {};
  const available = upd.available || '';
  let note = '';
  if (upd.state === 'error' && upd.error) note = localizeError(upd.error);
  else if (checking) note = t('cc.checking');
  else if (available) note = t('cc.available', { version: available });
  else if (checked) note = t('cc.upToDate');
  const canInstall = Boolean(available) || upd.state === 'ready';
  const auto = h('input', {
    type: 'checkbox',
    class: 'ccCheck',
    'data-cc': 'auto',
    checked: upd.autoUpdate !== false,
    onchange: async (ev) => {
      await updateCall('/api/update/settings', { autoUpdate: ev.currentTarget.checked });
      notify();
    },
  });
  return [
    h('label', { class: 'ccRow' }, h('span', { class: 'ccLabel' }, t('cc.autoUpdate')), auto),
    h('div', { class: 'ccRow' },
      h('div', { class: 'ccText' },
        h('span', { class: 'ccLabel' }, t('cc.updates')),
        note ? h('span', { class: 'ccDesc', role: 'status' }, note) : null,
      ),
      h('button', {
        type: 'button',
        class: canInstall ? 'gdBtnPrimary ccBtn' : 'ccBtn',
        'data-cc': 'update',
        disabled: checking,
        onclick: canInstall
          ? async () => {
              await updateCall('/api/update/install', {});
              notify();
            }
          : checkForUpdates,
      }, t(checking ? 'cc.checking' : canInstall ? (upd.state === 'ready' ? 'cc.restart' : 'cc.install') : 'cc.check')),
    ),
  ];
}

function lastSeen(raw) {
  if (!raw || typeof raw !== 'string') return '';
  const ts = Date.parse(raw);
  if (!Number.isFinite(ts) || new Date(ts).getUTCFullYear() < 2000) return '';
  const elapsed = Math.max(0, Math.floor((Date.now() - ts) / 1000));
  if (elapsed < 60) return t('time.justNow');
  if (elapsed < 3600) return t('time.minAgo', { n: Math.floor(elapsed / 60) });
  if (elapsed < 86400) return t('time.hourAgo', { n: Math.floor(elapsed / 3600) });
  return t('time.dayAgo', { n: Math.floor(elapsed / 86400) });
}

function wakeRows(showToast) {
  const peers = (Array.isArray(lastStatus?.wakeablePeers) ? lastStatus.wakeablePeers : []).filter((p) => p?.mac);
  if (!peers.length) return [];
  return [
    h('span', { class: 'ccDesc' }, t('wol.section')),
    ...peers.map((peer) => {
      const rel = lastSeen(peer.lastSeen);
      const btn = h('button', {
        type: 'button',
        class: 'ccBtn',
        'data-cc': 'wake-' + peer.mac,
        onclick: async () => {
          btn.disabled = true;
          try {
            const payload = { mac: peer.mac };
            if (peer.broadcast) payload.broadcast = peer.broadcast;
            const res = await api('/api/wake', 'POST', payload);
            showToast?.(t('wol.sentVia', { host: res?.via || lastStatus?.name || '' }), 4000);
          } catch (error) {
            showToast?.(error?.message || t('wol.failed'), 5000);
          } finally {
            btn.disabled = false;
          }
        },
      }, t('wol.wake'));
      return h('div', { class: 'ccRow' },
        h('div', { class: 'ccText' },
          h('span', { class: 'ccLabel' }, peer.name || peer.mac),
          h('span', { class: 'ccDesc' }, rel ? `${t('wol.offline')} · ${rel}` : t('wol.offline')),
        ),
        btn,
      );
    }),
  ];
}

function infoRow(label, value) {
  return h('div', { class: 'ccRow' }, h('span', { class: 'ccLabel' }, label), h('span', { class: 'ccValue' }, value));
}

export function buildHostSection({ showToast } = {}) {
  const code = lastStatus?.direct?.token || '';
  const repo = lastStatus?.repoUrl || REPO_URL;
  return [
    code ? codeRow(code) : null,
    ...updateRows(),
    failure(hostFailed),
    ...wakeRows(showToast),
    lastStatus?.version ? infoRow(t('cc.version'), 'v' + lastStatus.version) : null,
    infoRow(t('cc.licence'), 'AGPL-3.0-only'),
    h('a', { class: 'ccLink', href: repo, target: '_blank', rel: 'noopener noreferrer' },
      h('span', {}, repo.replace(/^https?:\/\//, '')),
      h('span', { 'aria-hidden': 'true' }, '↗'),
    ),
  ].filter(Boolean);
}

// An unlocked desktop needs no password: empty and remove the box on every surface, even while it
// is being typed in, so the repaints that spare a focused field can run.
function dropUnlockBoxes() {
  if (!lastStatus || lastStatus.screenLocked) return;
  for (const box of document.querySelectorAll('.gdUnlockBox')) {
    const input = box.querySelector('input');
    input.onblur = null;
    input.value = '';
    box.remove();
  }
}

// A repaint skipped to keep the password field runs once the empty field is left.
function repaintAfterTyping(slot, input) {
  input.onblur = () => {
    if (!input.value) setTimeout(() => renderConnectionControls(slot), 0);
  };
}

export function renderConnectionControls(slot = document.getElementById('gdConnControls')) {
  if (!slot) return;
  dropUnlockBoxes();
  if (slot.closest('#connection')?.hidden) return;
  const active = document.activeElement;
  if (active?.tagName === 'INPUT' && slot.contains(active)) {
    repaintAfterTyping(slot, active);
    return;
  }
  const focusKey = slot.contains(active) ? active.dataset.cc : null;
  if (qualityMenus) qualityMenus.sync(savedQuality());
  else {
    qualityMenus = renderQualityMenus({
      value: savedQuality(),
      onChange: (id) => {
        saveQuality(id);
        window.dispatchEvent(new CustomEvent('ghostdesk:quality', { detail: id }));
      },
      h,
      switchRow,
    });
    slot.replaceChildren(...qualityMenus.nodes);
  }
  // The menus stay in the page: taking them out would close one the user has open.
  const kept = qualityMenus.nodes;
  for (const node of [...slot.children]) if (!kept.includes(node)) node.remove();
  kept[0].before(
    h('p', { class: 'gdSectionLabel' }, t('cc.mode')),
    modeSegmented(),
    h('p', { class: 'gdSectionLabel' }, t('cc.quality')),
  );
  kept.at(-1).after(...[lastStatus?.screenLocked ? buildUnlockBox() : null, failure(sessionFailed)].filter(Boolean));
  if (focusKey) slot.querySelector(`[data-cc="${focusKey}"]`)?.focus({ preventScroll: true });
}
