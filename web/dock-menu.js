/* GhostDesk — Compact mobile dock overflow dropdown menu */

const $ = (id) => document.getElementById(id);

function buildMenuIcon(pathData) {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('viewBox', '0 0 16 16');
  svg.setAttribute('width', '15');
  svg.setAttribute('height', '15');
  svg.setAttribute('fill', 'none');
  svg.setAttribute('stroke', 'currentColor');
  svg.setAttribute('stroke-width', '1.5');
  svg.setAttribute('stroke-linecap', 'round');
  svg.setAttribute('stroke-linejoin', 'round');
  svg.setAttribute('aria-hidden', 'true');
  svg.innerHTML = pathData;
  return svg;
}

function makeItem({ label, meta, icon, dot, onSelect }) {
  const btn = document.createElement('button');
  btn.type = 'button';
  btn.className = 'dockMoreItem';
  btn.setAttribute('role', 'menuitem');

  const left = document.createElement('span');
  left.className = 'dockMoreLeft';
  if (icon) left.append(buildMenuIcon(icon));

  const title = document.createElement('span');
  title.className = 'dockMoreLabel';
  title.textContent = label;
  left.append(title);

  if (dot) {
    const dotEl = document.createElement('span');
    dotEl.className = 'badgeDot';
    dotEl.setAttribute('aria-hidden', 'true');
    left.append(dotEl);
  }

  btn.append(left);

  if (meta) {
    const pill = document.createElement('span');
    pill.className = 'dockMoreMeta';
    pill.textContent = meta;
    btn.append(pill);
  }

  btn.onclick = () => onSelect();
  return btn;
}

export function installDockMenu({
  toolbar,
  moreButton,
  menu,
  onBeforeOpen,
  onAfterClose,
}) {
  if (!moreButton || !menu) {
    return {
      isOpen: () => false,
      close: () => {},
      toggle: () => {},
    };
  }

  const isOpen = () => !menu.hidden;

  function close() {
    if (menu.hidden) return;
    menu.hidden = true;
    moreButton.setAttribute('aria-expanded', 'false');
    onAfterClose?.();
  }

  function triggerTarget(id) {
    const target = $(id);
    if (!target || target.disabled) return;
    close();
    target.click();
  }

  function renderItems() {
    const items = [];
    const dispBtn = $('displayButton');
    const dispLabel = dispBtn?.querySelector('.btnLabel')?.textContent?.trim() || '';
    const dispDot = Boolean($('displayMismatchDot') && !$('displayMismatchDot').hidden);
    if (dispBtn) {
      items.push(makeItem({
        label: 'Display',
        meta: dispLabel && dispLabel !== 'Display' ? dispLabel : '',
        dot: dispDot,
        icon: '<rect x="1.75" y="2.5" width="12.5" height="8.5" rx="1.5" /><path d="M5.5 13.75h5M8 11v2.75" />',
        onSelect: () => triggerTarget('displayButton'),
      }));
    }

    const qBtn = $('qualityButton');
    const qLabel = qBtn?.querySelector('.btnLabel')?.textContent?.trim() || '';
    if (qBtn) {
      items.push(makeItem({
        label: 'Stream & quality',
        meta: qLabel,
        icon: '<path d="M2.5 4.5h7m2.5 0h1.5M2.5 11.5h1.5m2.5 0h7" /><circle cx="10.75" cy="4.5" r="1.5" /><circle cx="5.25" cy="11.5" r="1.5" />',
        onSelect: () => triggerTarget('qualityButton'),
      }));
    }

    const soundBtn = $('sound');
    if (soundBtn) {
      const on = soundBtn.getAttribute('aria-pressed') === 'true';
      items.push(makeItem({
        label: 'Sound',
        meta: on ? 'On' : 'Muted',
        icon: '<path d="M8 3.25 4.75 6H2.5v4h2.25L8 12.75V3.25Z" /><path d="M10.75 5.75a3.2 3.2 0 0 1 0 4.5" />',
        onSelect: () => triggerTarget('sound'),
      }));
    }

    const clipBtn = $('clipboardButton');
    if (clipBtn) {
      items.push(makeItem({
        label: 'Clipboard',
        icon: '<rect x="3.5" y="3.5" width="9" height="10.5" rx="1.5" /><path d="M6 3.5V2.75A.75.75 0 0 1 6.75 2h2.5a.75.75 0 0 1 .75.75v.75" />',
        onSelect: () => triggerTarget('clipboardButton'),
      }));
    }

    const sendBtn = $('sendFileButton');
    if (sendBtn) {
      items.push(makeItem({
        label: 'Send file',
        icon: '<path d="M8 10.5V2.75M5.25 5.5 8 2.75l2.75 2.75" /><path d="M2.75 10.25v2A1.25 1.25 0 0 0 4 13.5h8a1.25 1.25 0 0 0 1.25-1.25v-2" />',
        onSelect: () => triggerTarget('sendFileButton'),
      }));
    }

    const screenBtn = $('gdScreenBtn');
    if (screenBtn) {
      const isOff = screenBtn.getAttribute('aria-pressed') === 'true';
      items.push(makeItem({
        label: 'Physical screen',
        meta: isOff ? 'Off' : 'On',
        icon: '<path d="M8 2.25v4.5M4.6 4.2a5 5 0 1 0 6.8 0" />',
        onSelect: () => triggerTarget('gdScreenBtn'),
      }));
    }

    const settingsBtn = $('gdSettingsBtn');
    if (settingsBtn) {
      items.push(makeItem({
        label: 'Session & settings',
        icon: '<circle cx="8" cy="8" r="2.2" /><path d="M8 1.9v1.5M8 12.6v1.5M1.9 8h1.5M12.6 8h1.5M3.7 3.7l1.1 1.1M11.2 11.2l1.1 1.1M12.3 3.7l-1.1 1.1M4.8 11.2l-1.1 1.1" />',
        onSelect: () => triggerTarget('gdSettingsBtn'),
      }));
    }

    const fullBtn = $('full');
    if (fullBtn && !fullBtn.hidden && !document.body.classList.contains('touch-mode')) {
      const active = fullBtn.dataset.fullscreen === 'true';
      items.push(makeItem({
        label: active ? 'Exit full screen' : 'Full screen',
        icon: '<path d="M2.5 5.75V2.5h3.25M10.25 2.5h3.25v3.25M13.5 10.25v3.25h-3.25M5.75 13.5H2.5v-3.25" />',
        onSelect: () => triggerTarget('full'),
      }));
    }

    const updBtn = $('updateButton');
    if (updBtn && !updBtn.hidden) {
      items.push(makeItem({
        label: 'Update host',
        meta: updBtn.dataset.state || 'Available',
        icon: '<circle cx="8" cy="8" r="6" /><path d="M8 10.5V5.5M5.75 7.75 8 5.5l2.25 2.25" />',
        onSelect: () => triggerTarget('updateButton'),
      }));
    }

    menu.replaceChildren(...items);
  }

  function open() {
    onBeforeOpen?.();
    renderItems();
    menu.hidden = false;
    moreButton.setAttribute('aria-expanded', 'true');
  }

  function toggle() {
    if (isOpen()) close();
    else open();
  }

  moreButton.onclick = (e) => {
    e.stopPropagation();
    toggle();
  };

  document.addEventListener('pointerdown', (e) => {
    if (!isOpen()) return;
    if (menu.contains(e.target) || moreButton.contains(e.target)) return;
    close();
  });

  document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape' && isOpen()) {
      e.preventDefault();
      close();
    }
  });

  window.addEventListener('resize', () => {
    if (isOpen()) close();
  });

  return { isOpen, close, toggle };
}
