import { api } from './api.js';
import { copyTextToClipboard } from './clipboard-data.js';
import { t } from './i18n.js';
import { QUALITY_IDS, qualityParams } from './quality.js';
import { h, switchRow } from './session-controls.js';

export function formatNetworkPath(path) {
  if (!path) return '';
  if (path === 'direct') return t('read.direct');
  if (path.startsWith('relay:')) {
    const region = path.slice(6).trim();
    return region ? 'DERP (' + region + ')' : 'DERP';
  }
  return '';
}

export function el(tag, text, css) {
  const n = document.createElement(tag);
  if (text) n.textContent = text;
  if (css) n.className = css;
  return n;
}

export function segmentedField(parent, label, choices, selected, onChange) {
  const row = el('div', null, 'field');
  const group = el('div', null, 'segmented');
  group.setAttribute('role', 'group');
  group.setAttribute('aria-label', label);
  const buttons = [];
  for (const [value, title] of choices) {
    const button = el('button', title);
    button.type = 'button';
    button.setAttribute('aria-pressed', String(value === selected));
    button.onclick = () => {
      for (const item of buttons) item.setAttribute('aria-pressed', String(item === button));
      onChange(value);
    };
    buttons.push(button);
    group.append(button);
  }
  row.append(el('span', label), group);
  parent.append(row);
  return row;
}

function describeQuality(id) {
  const { fps, maxBitrateMbps, maxLong, maxShort } = qualityParams(id);
  return maxLong === null ? t('cc.nativeDesc') : `${maxLong} × ${maxShort} · ${fps} fps · ${maxBitrateMbps} Mbps`;
}

function stackRow(label, value) {
  return h('div', { class: 'ccRow ccStack' }, h('span', { class: 'ccLabel' }, label), h('span', { class: 'ccValue' }, value));
}

export function renderStreamSection({
  panel,
  content,
  getHost,
  getDisplay,
  getPrefs,
  getCurrent,
  save,
  codecName,
  preference,
  setQuality,
  refreshHud,
  subscribeRtcStats,
  getLatestRtcStats,
}) {
  const prefs = getPrefs();
  const group = h('div', { class: 'ccSeg ccSeg2', role: 'group', 'aria-label': t('cc.quality') });
  const description = h('span', { class: 'ccDesc' });
  const syncQualityUi = (quality) => {
    [...group.children].forEach((button, i) => button.setAttribute('aria-pressed', String(QUALITY_IDS[i] === quality)));
    description.textContent = describeQuality(quality);
  };
  for (const id of QUALITY_IDS) {
    group.append(h('button', { type: 'button', onclick: () => setQuality(id) }, t('quality.' + id)));
  }
  syncQualityUi(prefs.quality);
  content.append(group, description, switchRow(t('panel.statsHud'), prefs.hud, (on) => {
    const currentPrefs = getPrefs();
    if (!currentPrefs) return;
    currentPrefs.hud = on;
    save();
    refreshHud();
  }));
  const details = el('details');
  const summary = el('summary', t('panel.advanced'));
  details.append(summary);
  const browserCodecs = window.RTCRtpReceiver?.getCapabilities?.('video')?.codecs;
  const supported = (getHost().codecs || []).filter(
    (c) => !browserCodecs || browserCodecs.some((b) => codecName(b.mimeType) === codecName(c)),
  );
  const codecSelect = h('select', { 'aria-label': t('panel.codec') });
  for (const [value, title] of [['auto', t('panel.automatic')], ...supported.map((c) => [c, c])]) {
    codecSelect.add(new Option(title, value));
  }
  codecSelect.value = prefs.codec;
  codecSelect.onchange = () => preference('codec', codecSelect.value);
  details.append(h('label', { class: 'ccRow' }, h('span', { class: 'ccLabel' }, t('panel.codec')), codecSelect));
  if (getDisplay()?.hdr === true) {
    details.append(switchRow(t('panel.hdr'), prefs.hdr, (on) => preference('hdr', on)));
  }
  const hostInfo = getHost();
  details.append(
    stackRow(t('cc.encoder'), hostInfo.encoderBackend || t('panel.automatic')),
    ...(hostInfo.encoderVendor ? [stackRow(t('cc.gpu'), hostInfo.encoderVendor)] : []),
    stackRow(t('cc.codecs'), (hostInfo.codecs || ['H264']).join(' · ')),
  );
  const readings = el('dl', null, 'readings');
  function reading(label) {
    const value = el('dd', t('read.waitMedia'));
    readings.append(el('dt', label), value);
    return value;
  }
  const sender = reading(t('read.encoder'));
  const receiver = reading(t('read.decoder'));
  const network = reading(t('read.connection'));
  const relayFixRow = el('dd', null, 'relay-fix-row');
  relayFixRow.hidden = true;
  const relayFixBtn = el('button', t('panel.relayFixAction'), 'relay-fix-btn');
  relayFixBtn.type = 'button';
  let relayCopyTimer = null;
  let stopStats = null;
  let previousSession, previousSender, previousReceiver, samplingSender;
  let lastNetworkPath = '';
  let lastRttText = '';
  let lastMbpsText = '';

  relayFixBtn.onclick = async () => {
    const path = formatNetworkPath(lastNetworkPath) || 'DERP';
    const detail = lastRttText ? ' (' + lastRttText + ')' : '';
    const host = getHost().name || 'this host';
    const prompt = t('panel.relayFixPrompt', { path, detail, host });
    await copyTextToClipboard(prompt);
    relayFixBtn.textContent = t('panel.relayFixCopied');
    clearTimeout(relayCopyTimer);
    relayCopyTimer = setTimeout(() => {
      relayCopyTimer = null;
      relayFixBtn.textContent = t('panel.relayFixAction');
    }, 1800);
  };
  relayFixRow.append(relayFixBtn);
  readings.append(relayFixRow);
  details.append(readings);
  content.append(details);

  const join = (...values) => values.filter(Boolean).join(' · ');
  const renderNetwork = () => {
    network.textContent = join(formatNetworkPath(lastNetworkPath), lastRttText, lastMbpsText) || t('read.waitNetwork');
    relayFixRow.hidden = !lastNetworkPath.startsWith('relay:');
  };
  const isVisible = (session) =>
    document.visibilityState === 'visible' &&
    session === getCurrent() &&
    panel.open &&
    details.open &&
    details.isConnected;

  function mediaReadout(record, implementation, efficient, timeKey, frameKey, previous) {
    const count = record[frameKey] - (previous?.[frameKey] ?? 0);
    const seconds = record[timeKey] - (previous?.[timeKey] ?? 0);
    return join(
      record[implementation],
      record[efficient] === true && 'HW',
      record.frameWidth && record.frameHeight && record.frameWidth + ' × ' + record.frameHeight,
      Number.isFinite(record.framesPerSecond) && Math.round(record.framesPerSecond) + ' fps',
      count > 0 && seconds >= 0 && `${((seconds * 1000) / count).toFixed(1)} ms/f`,
    );
  }
  async function readSender(session) {
    if (samplingSender || !session?.id || !isVisible(session)) return;
    samplingSender = true;
    try {
      const record = await api('/api/sessions/' + encodeURIComponent(session.id) + '/stats');
      if (!isVisible(session)) return;
      sender.textContent =
        mediaReadout(
          record,
          'encoderImplementation',
          'powerEfficientEncoder',
          'totalEncodeTime',
          'framesEncoded',
          previousSender,
        ) || t('read.waitEncoder');
      lastNetworkPath = record.networkPath || '';
      renderNetwork();
      previousSender = record;
    } catch (error) {
      if (isVisible(session)) sender.textContent = error?.message || String(error);
    } finally {
      samplingSender = false;
    }
  }
  function applyReceiverReport(session, report) {
    if (session !== getCurrent() || !panel.open || !details.isConnected || !report) return;
    const inbound = [...report.values()].find(
      (r) => r.type === 'inbound-rtp' && r.kind === 'video',
    );
    if (!inbound) return;
    const codec = report.get(inbound.codecId)?.mimeType?.split('/')[1];
    if (codec && getPrefs()?.codec === 'auto')
      codecSelect.options[0].text = t('panel.automaticCodec', { codec });
    if (!details.open) return;
    const pair = report.get(report.get(inbound.transportId)?.selectedCandidatePairId);
    const dt = previousReceiver ? (inbound.timestamp - previousReceiver.timestamp) / 1000 : 0;
    const bits = (inbound.bytesReceived - previousReceiver?.bytesReceived) * 8;
    receiver.textContent = join(
      codec,
      mediaReadout(
        inbound,
        'decoderImplementation',
        'powerEfficientDecoder',
        'totalDecodeTime',
        'framesDecoded',
        previousReceiver,
      ),
      Number.isFinite(inbound.framesDropped) && t('read.dropped', { n: inbound.framesDropped }),
    );
    lastRttText = Number.isFinite(pair?.currentRoundTripTime)
      ? `${Math.round(pair.currentRoundTripTime * 1000)} ms RTT`
      : '';
    lastMbpsText = dt > 0 && bits >= 0 ? (bits / 1e6 / dt).toFixed(1) + ' Mbps' : '';
    renderNetwork();
    previousReceiver = inbound;
  }
  const resetSessionStats = (session) => {
    if (session === previousSession) return;
    previousSession = session;
    previousReceiver = previousSender = null;
    lastNetworkPath = lastRttText = lastMbpsText = '';
  };
  const onStatsTick = (session, report, error) => {
    if (!session?.id || !isVisible(session)) return;
    resetSessionStats(session);
    if (error) receiver.textContent = error?.message || String(error);
    else if (report) applyReceiverReport(session, report);
    void readSender(session);
  };
  details.ontoggle = () => {
    stopStats?.();
    stopStats = null;
    if (!details.open) return;
    const session = getCurrent();
    if (session?.id && isVisible(session)) {
      resetSessionStats(session);
      const cached = getLatestRtcStats?.(session);
      if (cached) applyReceiverReport(session, cached);
      void readSender(session);
    }
    if (subscribeRtcStats) {
      stopStats = subscribeRtcStats(onStatsTick);
    }
  };
  const current = getCurrent();
  if (current) {
    const cached = getLatestRtcStats?.(current);
    if (cached) applyReceiverReport(current, cached);
    else current.pc.getStats().then((report) => applyReceiverReport(current, report)).catch((error) => {
      if (current === getCurrent() && panel.open && details.isConnected) receiver.textContent = error.message;
    });
  }

  return {
    syncQualityUi,
    dispose() {
      stopStats?.();
      stopStats = null;
      clearTimeout(relayCopyTimer);
      relayCopyTimer = null;
    },
  };
}
