/* GhostDesk — Session Modes, Game Presets, Screen-Off Control, Win+L Unlock & Settings/About UI */
import { api } from './api.js';
import { loadQuality, saveQuality } from './quality.js';

const REPO_URL = 'https://github.com/faycalrafa/ghostdesk';

const PRESETS = [
  { id: 'game_720p60', label: 'Game 720p·60', desc: '1280×720 · 60fps · 7 Mbps' },
  { id: 'game_720p30', label: 'Game 720p·30', desc: '1280×720 · 30fps · 4 Mbps' },
  { id: 'native', label: 'Native', desc: 'Full desktop resolution' },
  { id: 'saver', label: 'Data Saver', desc: '720p · 30fps · 2.5 Mbps' },
];

const SESSION_MODES = [
  { id: 'open_physical', label: 'Open', desc: 'Control active desktop (auto-wakes screen)' },
  { id: 'open_virtual_privacy', label: 'Screen-Off', desc: 'Virtual display with physical monitor off' },
  { id: 'new_isolated', label: 'New Session', desc: 'Isolated headless Wayland desktop' },
];

let lastStatus = null;
let activeTab = 'session';
let tokenRevealed = false;

// Migration needs the shown display's saved prefs, or a legacy Data Saver choice would be lost.
function getSavedPreset() {
  let savedPrefs = null;
  try {
    const [, route, routeId] = location.pathname.split('/');
    const id = route === 'display' && routeId
      ? decodeURIComponent(routeId)
      : localStorage.getItem('ghostdesk.lastDisplay');
    savedPrefs = JSON.parse(localStorage.getItem('ghostdesk.display.' + id) || 'null');
  } catch {}
  return loadQuality(savedPrefs);
}

function setSavedPreset(id) {
  saveQuality(id);
  window.dispatchEvent(new CustomEvent('ghostdesk:quality', { detail: id }));
}

function h(tag, attrs = {}, ...children) {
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

async function fetchStatus() {
  try {
    const res = await fetch('/api/status', { cache: 'no-store' });
    if (res.ok) lastStatus = await res.json();
  } catch {}
  syncConnectionWidgets();
  return lastStatus;
}

async function switchMode(mode, msgEl) {
  if (msgEl) msgEl.textContent = 'Switching session mode…';
  try {
    const r = await api('/api/session/mode', 'POST', { mode });
    if (lastStatus) {
      lastStatus.sessionMode = r.mode || mode;
      lastStatus.isolatedRunning = Boolean(r.isolatedRunning);
      lastStatus.screenPower = r.screenPower || lastStatus.screenPower;
    }
    if (msgEl) {
      msgEl.className = 'gdMetaDesc gdStatusOk';
      msgEl.textContent = `Active: ${mode.replaceAll('_', ' ')}`;
    }
    syncConnectionWidgets();
    renderDialogBody();
  } catch (err) {
    if (msgEl) {
      msgEl.className = 'gdMetaDesc gdStatusErr';
      msgEl.textContent = err?.detail || err?.message || 'Failed to switch mode';
    }
  }
}

async function toggleScreenPower(on, msgEl) {
  if (msgEl) msgEl.textContent = on ? 'Waking monitor…' : 'Turning monitor off…';
  try {
    const r = await api('/api/power/screen', 'POST', { on });
    if (lastStatus) lastStatus.screenPower = r.screenPower || (on ? 'on' : 'off');
    if (msgEl) {
      msgEl.className = 'gdMetaDesc gdStatusOk';
      msgEl.textContent = on ? 'Physical screen is ON' : 'Physical screen is OFF (privacy mode)';
    }
    syncConnectionWidgets();
    renderDialogBody();
  } catch (err) {
    if (msgEl) {
      msgEl.className = 'gdMetaDesc gdStatusErr';
      msgEl.textContent = err?.detail || err?.message || 'DPMS command failed';
    }
  }
}

function buildUnlockBox(onUnlocked) {
  const errEl = h('div', { class: 'gdError', hidden: true });
  const input = h('input', {
    class: 'gdInput',
    type: 'password',
    placeholder: 'Linux account password',
    autocomplete: 'current-password',
    'aria-label': 'Linux account password',
  });
  const btn = h('button', { class: 'gdBtnPrimary', type: 'submit' }, 'Unlock');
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
        errEl.hidden = true;
        try {
          await api('/api/session/unlock', 'POST', { password: pw });
          if (lastStatus) lastStatus.screenLocked = false;
          syncConnectionWidgets();
          renderDialogBody();
          onUnlocked?.();
        } catch (err) {
          errEl.textContent = err?.detail || err?.message || 'Unlock failed';
          errEl.hidden = false;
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
    h('div', { class: 'gdRow' },
      h('span', { class: 'gdMetaTitle' }, 'Session Locked (Win+L)'),
      h('span', { class: 'gdChip gdStatusErr' }, 'locked'),
    ),
    h('div', { class: 'gdMetaDesc' }, 'Enter your Linux password to unlock this desktop remotely via PAM.'),
    form,
    errEl,
  );
}

function makeSegmented(items, selected, onSelect, extraClass = '') {
  const wrap = h('div', { class: `gdSegmented ${extraClass}`.trim(), role: 'group' });
  for (const item of items) {
    const b = h(
      'button',
      {
        type: 'button',
        'aria-pressed': String(item.id === selected),
        title: item.desc || item.label,
        onclick: () => onSelect(item.id),
      },
      item.label,
    );
    wrap.append(b);
  }
  return wrap;
}

function syncConnectionWidgets() {
  const slot = document.getElementById('gdConnControls');
  if (!slot) return;
  const curMode = lastStatus?.sessionMode || 'open_physical';
  const curPreset = getSavedPreset();
  const modeMsg = h('div', { class: 'gdMetaDesc' }, '');

  slot.replaceChildren(
    ...[
      h('p', { class: 'gdSectionLabel' }, 'Session Mode'),
      makeSegmented(SESSION_MODES, curMode, (m) => switchMode(m, modeMsg)),
      h('p', { class: 'gdSectionLabel' }, 'Stream Preset'),
      makeSegmented(PRESETS, curPreset, (id) => {
        setSavedPreset(id);
        syncConnectionWidgets();
        renderDialogBody();
      }, 'gdSeg4'),
      lastStatus?.screenLocked ? buildUnlockBox() : null,
      modeMsg,
    ].filter(Boolean),
  );

  const screenBtn = document.getElementById('gdScreenBtn');
  if (screenBtn) {
    const isOff = lastStatus?.screenPower === 'off';
    screenBtn.setAttribute('aria-pressed', String(isOff));
    const lbl = screenBtn.querySelector('.btnLabel');
    if (lbl) lbl.textContent = isOff ? 'Wake' : 'Screen Off';
  }
}

function renderDialogBody() {
  const body = document.getElementById('gdDlgBody');
  const tabs = document.getElementById('gdDlgTabs');
  if (!body || !tabs) return;
  for (const btn of tabs.querySelectorAll('button[data-tab]')) {
    btn.setAttribute('aria-selected', String(btn.dataset.tab === activeTab));
  }

  const msg = h('div', { class: 'gdMetaDesc' }, '');
  if (activeTab === 'session') {
    const curMode = lastStatus?.sessionMode || 'open_physical';
    const isOff = lastStatus?.screenPower === 'off';
    const sessionCode = lastStatus?.direct?.token || '';
    const codeCard = sessionCode
      ? h('div', { class: 'gdCard' },
          h('div', { class: 'gdRow' },
            h('div', {},
              h('div', { class: 'gdMetaTitle' }, 'Session Code'),
              h('div', { class: 'gdMetaDesc' }, 'Use for Direct LAN / VPN access. Via SSH: ghostdesk status'),
            ),
            h('span', { class: 'gdChip' }, tokenRevealed ? sessionCode : '••••••'),
          ),
          h('div', { class: 'gdRow' },
            h('span', { class: 'gdMetaDesc' }, lastStatus?.direct?.enabled ? `Direct enabled (:${lastStatus.direct.port || 7444})` : 'Direct mode disabled'),
            h('div', { class: 'gdRow', style: 'gap:6px' },
              h('button', {
                type: 'button',
                onclick: () => {
                  tokenRevealed = !tokenRevealed;
                  renderDialogBody();
                },
              }, tokenRevealed ? 'Hide' : 'View'),
              h('button', {
                type: 'button',
                onclick: async (ev) => {
                  try {
                    await navigator.clipboard.writeText(sessionCode);
                    ev.currentTarget.textContent = 'Copied';
                    setTimeout(() => { ev.target && (ev.target.textContent = 'Copy Code'); }, 1400);
                  } catch {}
                },
              }, 'Copy Code'),
            ),
          ),
        )
      : null;
    body.replaceChildren(
      ...[
        codeCard,
        h('div', { class: 'gdCard' },
          h('div', { class: 'gdRow' },
            h('span', { class: 'gdMetaTitle' }, 'Session Mode'),
            h('span', { class: 'gdChip' }, curMode),
          ),
          makeSegmented(SESSION_MODES, curMode, (m) => switchMode(m, msg)),
          h('div', { class: 'gdMetaDesc' }, SESSION_MODES.find((x) => x.id === curMode)?.desc || ''),
        ),
        h('div', { class: 'gdCard' },
          h('div', { class: 'gdRow' },
            h('div', {},
              h('div', { class: 'gdMetaTitle' }, 'Physical Monitor (DPMS)'),
              h('div', { class: 'gdMetaDesc' }, 'Keep your desk dark while controlling your open session.'),
            ),
            h('span', { class: `gdChip ${isOff ? 'gdStatusErr' : 'gdStatusOk'}` }, isOff ? 'off' : (lastStatus?.screenPower || 'on')),
          ),
          h('div', { class: 'gdRow' },
            h('button', { type: 'button', onclick: () => toggleScreenPower(false, msg) }, 'Turn Screen Off'),
            h('button', { type: 'button', class: 'gdBtnPrimary', onclick: () => toggleScreenPower(true, msg) }, 'Wake Screen'),
          ),
        ),
        lastStatus?.isolatedRunning
          ? h('div', { class: 'gdCard' },
              h('div', { class: 'gdRow' },
                h('span', { class: 'gdMetaTitle' }, 'Isolated Session Active'),
                h('span', { class: 'gdChip' }, lastStatus.isolatedSocket || 'virtual'),
              ),
              h('button', { type: 'button', onclick: () => switchMode('open_physical', msg) }, 'End Isolated Session'),
            )
          : null,
        lastStatus?.screenLocked ? buildUnlockBox() : null,
        msg,
      ].filter(Boolean),
    );
    return;
  }

  if (activeTab === 'stream') {
    const curPreset = getSavedPreset();
    const pObj = PRESETS.find((p) => p.id === curPreset) || PRESETS[0];
    body.replaceChildren(
      h('div', { class: 'gdCard' },
        h('div', { class: 'gdRow' },
          h('span', { class: 'gdMetaTitle' }, 'Game & Stream Preset'),
          h('span', { class: 'gdChip' }, curPreset),
        ),
        makeSegmented(PRESETS, curPreset, (id) => {
          setSavedPreset(id);
          renderDialogBody();
          syncConnectionWidgets();
        }, 'gdSeg4'),
        h('div', { class: 'gdMetaDesc' }, pObj.desc),
      ),
      h('div', { class: 'gdCard' },
        h('div', { class: 'gdRow' },
          h('span', { class: 'gdMetaTitle' }, 'Hardware Encoder'),
          h('span', { class: 'gdChip' }, lastStatus?.encoderBackend || 'auto'),
        ),
        h('div', { class: 'gdRow' },
          h('span', { class: 'gdMetaDesc' }, 'Driver / GPU'),
          h('span', { class: 'gdChip' }, lastStatus?.encoderVendor || 'detected at encode'),
        ),
        h('div', { class: 'gdRow' },
          h('span', { class: 'gdMetaDesc' }, 'Codecs'),
          h('span', { class: 'gdChip' }, (lastStatus?.codecs || ['H264']).join(' · ')),
        ),
      ),
    );
    return;
  }

  /* Settings & About Tab */
  const upd = lastStatus?.update || {};
  const updState = upd.state || 'idle';
  const updAvail = upd.available || '';
  const autoUpd = upd.autoUpdate !== false;
  const updMsg = h('div', { class: 'gdMetaDesc' }, upd.error || (updAvail ? `Update v${updAvail} is available.` : `State: ${updState}`));
  const updatesCard = h('div', { class: 'gdCard' },
    h('div', { class: 'gdRow' },
      h('div', {},
        h('div', { class: 'gdMetaTitle' }, 'Updates (GitHub OTA)'),
        h('div', { class: 'gdMetaDesc' }, 'Downloads & verifies SHA-256 bundle from GitHub Releases.'),
      ),
      h('span', { class: `gdChip ${updAvail || updState === 'ready' ? 'gdStatusOk' : (updState === 'error' ? 'gdStatusErr' : '')}` },
        updAvail ? `v${updAvail}` : updState),
    ),
    h('div', { class: 'gdRow' },
      h('label', { class: 'gdMetaDesc', style: 'display:flex;align-items:center;gap:6px;cursor:pointer' },
        h('input', {
          type: 'checkbox',
          checked: autoUpd,
          onchange: async (ev) => {
            try {
              const r = await api('/api/update/settings', 'POST', { autoUpdate: ev.currentTarget.checked });
              if (lastStatus && r?.update) lastStatus.update = r.update;
              renderDialogBody();
            } catch (err) {
              updMsg.className = 'gdMetaDesc gdStatusErr';
              updMsg.textContent = err?.detail || err?.message || 'Failed to save setting';
            }
          },
        }),
        'Auto-update silently',
      ),
      h('div', { class: 'gdRow', style: 'gap:6px' },
        h('button', {
          type: 'button',
          onclick: async () => {
            updMsg.textContent = 'Checking GitHub Releases…';
            try {
              const r = await api('/api/update/check', 'POST', {});
              if (lastStatus && r?.update) lastStatus.update = r.update;
              renderDialogBody();
            } catch (err) {
              updMsg.className = 'gdMetaDesc gdStatusErr';
              updMsg.textContent = err?.detail || err?.message || 'Check failed';
            }
          },
        }, 'Check for Updates'),
        updAvail
          ? h('button', {
              type: 'button',
              class: 'gdBtnPrimary',
              onclick: async () => {
                updMsg.textContent = 'Downloading & staging OTA update…';
                try {
                  const r = await api('/api/update/install', 'POST', {});
                  if (lastStatus && r?.update) lastStatus.update = r.update;
                  renderDialogBody();
                } catch (err) {
                  updMsg.className = 'gdMetaDesc gdStatusErr';
                  updMsg.textContent = err?.detail || err?.message || 'Install failed';
                }
              },
            }, updState === 'ready' ? 'Restart to Apply' : 'Install Update Now')
          : null,
      ),
    ),
    updMsg,
  );
  body.replaceChildren(
    updatesCard,
    h('div', { class: 'gdCard' },
      h('div', { class: 'gdAboutHeader' },
        h('img', { src: '/icon-180.png', alt: 'GhostDesk' }),
        h('div', {},
          h('div', { class: 'gdRow' },
            h('span', { class: 'gdMetaTitle' }, 'GhostDesk'),
            h('span', { class: 'gdChip' }, `v${lastStatus?.version || '1.2.3'}`),
          ),
          h('div', { class: 'gdMetaDesc' }, 'A Faycal Rafa project'),
        ),
      ),
      h('div', { class: 'gdMetaDesc' },
        'Minimalist native P2P remote desktop host for Linux (Wayland / KDE neon / Ubuntu) and Windows. Built for fast startup, 720p 30/60fps iGPU/CPU game streaming, and screen-off virtual sessions.',
      ),
      h('a', {
        class: 'gdRepoLink',
        href: lastStatus?.repoUrl || REPO_URL,
        target: '_blank',
        rel: 'noopener noreferrer',
      },
        h('span', {}, 'github.com/faycalrafa/ghostdesk'),
        h('span', {}, '↗'),
      ),
      h('div', { class: 'gdRow' },
        h('span', { class: 'gdMetaDesc' }, 'License'),
        h('span', { class: 'gdChip' }, 'AGPL-3.0-only'),
      ),
      h('div', { class: 'gdMetaDesc' }, 'Native P2P remote desktop powered by TailRTC, TailHTTP, and TailOpus.'),
    ),
  );
}

function initGhostDeskUI() {
  const dlg = document.getElementById('gdDialog');
  const openBtn = document.getElementById('gdSettingsBtn');
  const closeBtn = document.getElementById('gdDlgClose');
  const screenBtn = document.getElementById('gdScreenBtn');
  const tabs = document.getElementById('gdDlgTabs');

  const openDialog = (tab = 'session') => {
    if (!dlg) return;
    activeTab = tab;
    renderDialogBody();
    if (!dlg.open) dlg.showModal();
    fetchStatus().then(() => renderDialogBody());
  };

  if (openBtn) openBtn.onclick = () => openDialog('settings');
  if (closeBtn && dlg) closeBtn.onclick = () => dlg.close();
  if (dlg) {
    dlg.addEventListener('click', (ev) => {
      if (ev.target === dlg) dlg.close();
    });
  }
  if (tabs) {
    tabs.addEventListener('click', (ev) => {
      const btn = ev.target.closest('button[data-tab]');
      if (!btn) return;
      activeTab = btn.dataset.tab;
      renderDialogBody();
    });
  }
  if (screenBtn) {
    screenBtn.onclick = async () => {
      const isOff = lastStatus?.screenPower === 'off';
      await toggleScreenPower(isOff);
    };
  }

  syncConnectionWidgets();
  fetchStatus();
  setInterval(() => {
    if (!document.hidden) fetchStatus();
  }, 5000);
}

if (document.readyState === 'loading') {
  document.addEventListener('DOMContentLoaded', initGhostDeskUI, { once: true });
} else {
  initGhostDeskUI();
}
