/* GhostDesk — resolution and refresh rate menus with the Data Saver switch, for the connection card and Control Center */
import { t } from './i18n.js';
import {
  REFRESH_RATES,
  RESOLUTIONS,
  lastQuality,
  makeQuality,
  qualityParams,
  refreshLabel,
  resolutionLabel,
  splitQuality,
} from './quality.js';

function describe(id, actualFps) {
  const { fps, maxBitrateMbps, maxLong, maxShort } = qualityParams(id, actualFps);
  if (maxLong === null) return t('cc.nativeDesc');
  const rate = fps ?? actualFps;
  const parts = [`${maxLong} × ${maxShort}`, rate ? refreshLabel(rate) : t('quality.auto')];
  // Auto's limit depends on the rate, which is only known once a display is open.
  if (rate) parts.push(`${maxBitrateMbps} Mbps`);
  return parts.join(' · ');
}

// `h` and `switchRow` are passed in: session-controls.js imports this file, so importing them would be a cycle.
export function renderQualityMenus({ value, onChange, h, switchRow, getFps }) {
  const menu = (labelKey, values, label) => {
    const select = h('select', { onchange: () => choose(makeQuality(resolution.select.value, refresh.select.value)) });
    for (const v of values) select.append(h('option', { value: v }, label(v)));
    return { select, node: h('label', { class: 'qualityField' }, h('span', { class: 'ccLabel' }, t(labelKey)), select) };
  };
  const resolution = menu('cc.resolution', RESOLUTIONS, resolutionLabel);
  const refresh = menu('cc.refresh', REFRESH_RATES, refreshLabel);
  const description = h('p', { class: 'ccDesc' });
  const saver = switchRow(t('quality.saver'), false, (on) => choose(on ? 'saver' : lastQuality()));

  function sync(id) {
    const on = id === 'saver';
    const chosen = splitQuality(id);
    resolution.select.value = chosen.resolution;
    refresh.select.value = chosen.refresh;
    resolution.select.disabled = refresh.select.disabled = on;
    saver.lastChild.setAttribute('aria-checked', String(on));
    description.textContent = describe(id, getFps?.());
  }
  function choose(id) {
    sync(id);
    onChange(id);
  }
  sync(value);
  return { nodes: [h('div', { class: 'qualityMenus' }, resolution.node, refresh.node), description, saver], sync };
}
