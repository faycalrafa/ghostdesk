/* GhostDesk — Control Center: session, stream, input and host controls on one page */
import { renderMappingSection } from './gamepad-mapping.js';
import { gamepadAvailability } from './gamepad.js';
import { t } from './i18n.js';
import { renderStreamSection } from './panel-stream.js';
import { buildHostSection, buildSessionSection, h, onStatusChange, switchRow } from './session-controls.js';

export function defaultHideVirtualMouse(stored) {
  if (stored === null || stored === undefined) return true;
  return stored === '1';
}

export function pointerModeFrom(touch, hidden) {
  if (touch === 'direct') return 'direct';
  return hidden ? 'trackpad' : 'buttons';
}

export function pointerStateFor(mode, hidden) {
  if (mode === 'direct') return { touch: 'direct', hidden: Boolean(hidden) };
  return { touch: 'mouse', hidden: mode === 'trackpad' };
}

function section(content, id, titleKey) {
  const node = h('section', { class: 'ccSection', 'data-section': id }, h('h3', {}, t(titleKey)));
  content.append(node);
  return node;
}

function renderInput(node, { touchViewer, input, getHost, canSwapCtrlCmd, getSwapCtrlCmd, setSwapCtrlCmd, getPointerMode, setPointerMode, closePanel }) {
  if (touchViewer) {
    const group = h('div', { class: 'ccSeg ccSeg3', role: 'group', 'aria-label': t('cc.pointer') });
    for (const [mode, key] of [['trackpad', 'cc.pointerTrackpad'], ['buttons', 'cc.pointerButtons'], ['direct', 'cc.pointerDirect']]) {
      group.append(h('button', {
        type: 'button',
        'aria-pressed': String(getPointerMode() === mode),
        'data-mode': mode,
        onclick: () => {
          setPointerMode(mode);
          for (const b of group.children) b.setAttribute('aria-pressed', String(b.dataset.mode === mode));
        },
      }, t(key)));
    }
    node.append(h('span', { class: 'ccLabel' }, t('cc.pointer')), group);
  }
  if (canSwapCtrlCmd) node.append(switchRow(t('panel.swapCtrlCmd'), getSwapCtrlCmd(), setSwapCtrlCmd));
  if (getHost()?.platform === 'windows') {
    node.append(h('button', {
      type: 'button',
      class: 'ccBtn ccWide',
      onclick: () => {
        input?.sendSas?.();
        closePanel();
      },
    }, t('panel.sendCad')));
  }
  if (gamepadAvailability({ bridge: globalThis.GhostDeskAndroid, host: getHost() }).button) renderMappingSection(node);
  node.hidden = node.children.length < 2;
}

export function renderControlCenter({ content, deps }) {
  content.append(h('div', { class: 'ccHeader' },
    h('h2', { tabindex: '-1' }, t('cc.title')),
    h('button', { type: 'button', class: 'ccClose', 'aria-label': t('cc.close'), onclick: () => deps.closePanel() }, '×'),
  ));
  const session = section(content, 'session', 'cc.session');
  let stream = null;
  if (deps.getPrefs() && deps.getDisplay()) {
    stream = renderStreamSection({ ...deps, content: section(content, 'stream', 'cc.stream') });
    renderInput(section(content, 'input', 'cc.input'), deps);
  }
  const host = section(content, 'host', 'cc.host');

  const rebuild = () => {
    const active = document.activeElement;
    const typing = active?.tagName === 'INPUT' && active.type !== 'checkbox';
    if (typing && (session.contains(active) || host.contains(active))) return;
    const focused = session.contains(active) || host.contains(active) ? active.dataset.cc : null;
    session.replaceChildren(session.firstChild, ...buildSessionSection());
    host.replaceChildren(host.firstChild, ...buildHostSection(deps));
    if (focused) content.querySelector(`[data-cc="${focused}"]`)?.focus({ preventScroll: true });
  };
  rebuild();
  const unsubscribe = onStatusChange(rebuild);

  return {
    syncQualityUi: stream?.syncQualityUi,
    dispose() {
      unsubscribe();
      stream?.dispose();
    },
  };
}
