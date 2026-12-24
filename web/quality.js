import { t } from './i18n.js';

export const RESOLUTIONS = ['360p', '480p', '720p', '1080p', 'native'];
export const REFRESH_RATES = ['30', '60', 'auto'];

const QUALITY_KEY = 'ghostdesk.quality';
const LAST_KEY = 'ghostdesk.quality.last';
const LEGACY_PRESET_KEY = 'ghostdesk.preset';
const DEFAULT_QUALITY = 'native-auto';
const DEFAULT_LAST = '720p-30';

// mbps: limit at 30 and at 60 fps
const BOXES = {
  '360p': { maxLong: 640, maxShort: 360, mbps: [1.5, 2.5] },
  '480p': { maxLong: 854, maxShort: 480, mbps: [2.5, 4] },
  '720p': { maxLong: 1280, maxShort: 720, mbps: [4, 7] },
  '1080p': { maxLong: 1920, maxShort: 1080, mbps: [8, 14] },
};
const SAVER = { fps: 30, maxBitrateMbps: 2.5, maxLong: 1280, maxShort: 720 };
const OLD_IDS = { native: 'native-auto', game_720p60: '720p-60', game_720p30: '720p-30' };

export function isQuality(id) {
  if (id === 'saver') return true;
  if (typeof id !== 'string') return false;
  const [resolution, refresh, extra] = id.split('-');
  return extra === undefined && RESOLUTIONS.includes(resolution) && REFRESH_RATES.includes(refresh);
}

export function makeQuality(resolution, refresh) {
  const id = `${resolution}-${refresh}`;
  return isQuality(id) ? id : DEFAULT_QUALITY;
}

// Data Saver answers with the fixed values it streams at.
export function splitQuality(id) {
  if (id === 'saver') return { resolution: '720p', refresh: '30' };
  const [resolution, refresh] = (isQuality(id) ? id : DEFAULT_QUALITY).split('-');
  return { resolution, refresh };
}

function known(id) {
  if (isQuality(id)) return id;
  return Object.hasOwn(OLD_IDS, id ?? '') ? OLD_IDS[id] : null;
}

export function migrateQuality({ stored, legacyPreset, savedPrefs } = {}) {
  return known(stored)
    ?? known(savedPrefs?.quality)
    ?? (savedPrefs?.dataSaver === true ? 'saver' : null)
    ?? known(legacyPreset)
    ?? DEFAULT_QUALITY;
}

export function loadQuality(savedPrefs) {
  let stored = null;
  let legacyPreset = null;
  try {
    stored = localStorage.getItem(QUALITY_KEY);
    legacyPreset = localStorage.getItem(LEGACY_PRESET_KEY);
  } catch {}
  const id = migrateQuality({ stored, legacyPreset, savedPrefs });
  saveQuality(id);
  try {
    localStorage.removeItem(LEGACY_PRESET_KEY);
  } catch {}
  return id;
}

export function saveQuality(id) {
  if (!isQuality(id)) return;
  try {
    localStorage.setItem(QUALITY_KEY, id);
    if (id !== 'saver') localStorage.setItem(LAST_KEY, id);
  } catch {}
}

// The choice Data Saver returns to when it is turned off.
export function lastQuality() {
  let last = null;
  try {
    last = localStorage.getItem(LAST_KEY);
  } catch {}
  return isQuality(last) && last !== 'saver' ? last : DEFAULT_LAST;
}

// actualFps is the rate Auto resolved to; it only affects Auto's limit.
export function qualityParams(id, actualFps = 60) {
  if (id === 'saver') return { ...SAVER };
  const { resolution, refresh } = splitQuality(id);
  const fps = refresh === 'auto' ? null : Number(refresh);
  const box = BOXES[resolution];
  if (!box) return { fps, maxBitrateMbps: null, maxLong: null, maxShort: null };
  let maxBitrateMbps = box.mbps[fps === 30 ? 0 : 1];
  if (fps === null && actualFps > 60) maxBitrateMbps = Math.round(maxBitrateMbps * 14) / 10;
  return { fps, maxBitrateMbps, maxLong: box.maxLong, maxShort: box.maxShort };
}

export function qualityMaxSize(id, nativeSize, display) {
  const { maxLong, maxShort } = qualityParams(id);
  if (maxLong === null) return nativeSize;
  const width = Number(display?.pixelWidth ?? display?.width) || 0;
  const height = Number(display?.pixelHeight ?? display?.height) || 0;
  const portrait = width > 0 && height > width;
  const maxWidth = portrait ? maxShort : maxLong;
  const maxHeight = portrait ? maxLong : maxShort;
  return {
    maxWidth: Math.min(maxWidth, nativeSize?.maxWidth ?? maxWidth),
    maxHeight: Math.min(maxHeight, nativeSize?.maxHeight ?? maxHeight),
  };
}

// The host paces from these; size and limit always travel as numbers of their own.
export function hostPacing(id) {
  if (id === 'saver') return { preset: 'saver', steady: false };
  return { preset: 'native', steady: splitQuality(id).refresh !== 'auto' };
}

export function resolutionLabel(resolution) {
  return resolution === 'native' ? t('quality.native') : resolution;
}

export function refreshLabel(refresh) {
  return refresh === 'auto' ? t('quality.auto') : t('quality.fps', { n: refresh });
}

export function qualityLabel(id) {
  if (id === 'saver') return t('quality.saver');
  const { resolution, refresh } = splitQuality(id);
  return `${resolutionLabel(resolution)} · ${refreshLabel(refresh)}`;
}
