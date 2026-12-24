/* GhostDesk — Compact mobile dock overflow dropdown menu */

import { t } from './i18n.js';
import { migrateQuality, qualityLabel } from './quality.js';

const $ = (id) => document.getElementById(id);

function selectedQuality() {
  let stored = null;
  try {
    stored = localStorage.getItem('ghostdesk.quality');
  } catch {}
  return migrateQuality({ stored });
}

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
    moreButton.focus({ preventScroll: true });
    target.click();
  }

  function renderItems() {
    const items = [];
    const add = (id, options) => {
      items.push(makeItem({ ...options, onSelect: () => triggerTarget(id) }));
    };

    // Play mode hides the floating keyboard button, so the menu offers it.
    if (document.body.classList.contains('gamepad-on') && $('dockKeyboard')) {
      add('dockKeyboard', {
        label: t('toolbar.keys'),
        icon: '<rect x="1.5" y="3.5" width="13" height="9" rx="1.5" /><path d="M4.25 6.5h.5M7 6.5h.5M9.75 6.5h.5M11.75 6.5h.5M5 9.5h6" />',
      });
    }

    const dispBtn = $('displayButton');
    if (dispBtn) {
      const current = dispBtn.querySelector('.btnLabel')?.textContent?.trim() || '';
      add('displayButton', {
        label: t('toolbar.display'),
        meta: current !== t('toolbar.display') ? current : '',
        dot: Boolean($('displayMismatchDot') && !$('displayMismatchDot').hidden),
        icon: '<rect x="1.75" y="2.5" width="12.5" height="8.5" rx="1.5" /><path d="M5.5 13.75h5M8 11v2.75" />',
      });
    }

    const soundBtn = $('sound');
    if (soundBtn) {
      add('sound', {
        label: t('toolbar.sound'),
        meta: t(soundBtn.getAttribute('aria-pressed') === 'true' ? 'panel.on' : 'dock.muted'),
        icon: '<path d="M8 3.25 4.75 6H2.5v4h2.25L8 12.75V3.25Z" /><path d="M10.75 5.75a3.2 3.2 0 0 1 0 4.5" />',
      });
    }

    if ($('clipboardButton')) {
      add('clipboardButton', {
        label: t('toolbar.clipboard'),
        icon: '<rect x="3.5" y="3.5" width="9" height="10.5" rx="1.5" /><path d="M6 3.5V2.75A.75.75 0 0 1 6.75 2h2.5a.75.75 0 0 1 .75.75v.75" />',
      });
    }

    if ($('sendFileButton')) {
      add('sendFileButton', {
        label: t('toolbar.sendFile'),
        icon: '<path d="M8 10.5V2.75M5.25 5.5 8 2.75l2.75 2.75" /><path d="M2.75 10.25v2A1.25 1.25 0 0 0 4 13.5h8a1.25 1.25 0 0 0 1.25-1.25v-2" />',
      });
    }

    if ($('controlCenterButton')) {
      const divider = document.createElement('div');
      divider.className = 'dockMoreDivider';
      divider.setAttribute('role', 'separator');
      items.push(divider);
      add('controlCenterButton', {
        label: t('cc.title'),
        meta: qualityLabel(selectedQuality()),
        icon: '<path d="M2.5 4.5h7m2.5 0h1.5M2.5 11.5h1.5m2.5 0h7" /><circle cx="10.75" cy="4.5" r="1.5" /><circle cx="5.25" cy="11.5" r="1.5" />',
      });
    }

    const fullBtn = $('full');
    if (fullBtn && !fullBtn.hidden && !document.body.classList.contains('touch-mode')) {
      add('full', {
        label: t(fullBtn.dataset.fullscreen === 'true' ? 'toolbar.exitFullscreen' : 'toolbar.fullscreen'),
        icon: '<path d="M2.5 5.75V2.5h3.25M10.25 2.5h3.25v3.25M13.5 10.25v3.25h-3.25M5.75 13.5H2.5v-3.25" />',
      });
    }

    const updBtn = $('updateButton');
    if (updBtn && !updBtn.hidden) {
      add('updateButton', {
        label: t('dock.updateHost'),
        dot: true,
        icon: '<circle cx="8" cy="8" r="6" /><path d="M8 10.5V5.5M5.75 7.75 8 5.5l2.25 2.25" />',
      });
    }

    menu.replaceChildren(...items);
  }

  const menuItems = () => [...menu.querySelectorAll('[role="menuitem"]')];

  menu.addEventListener('keydown', (e) => {
    const list = menuItems();
    const at = list.indexOf(document.activeElement);
    const next = {
      ArrowDown: (at + 1) % list.length,
      ArrowUp: (at <= 0 ? list.length : at) - 1,
      Home: 0,
      End: list.length - 1,
    }[e.key];
    if (next === undefined) return;
    e.preventDefault();
    e.stopPropagation();
    list[next]?.focus();
  });

  function open() {
    onBeforeOpen?.();
    renderItems();
    menu.hidden = false;
    moreButton.setAttribute('aria-expanded', 'true');
    menuItems()[0]?.focus();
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
      moreButton.focus({ preventScroll: true });
    }
  });

  window.addEventListener('resize', () => {
    if (isOpen()) close();
  });

  return { isOpen, close, toggle };
}
