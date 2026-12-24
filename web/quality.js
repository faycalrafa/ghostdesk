export const QUALITY_IDS = ['native', 'game_720p60', 'game_720p30', 'saver'];

const QUALITY_KEY = 'ghostdesk.quality';
const LEGACY_PRESET_KEY = 'ghostdesk.preset';

const PARAMS = {
  native: { fps: null, maxBitrateMbps: null, maxLong: null, maxShort: null },
  game_720p60: { fps: 60, maxBitrateMbps: 7, maxLong: 1280, maxShort: 720 },
  game_720p30: { fps: 30, maxBitrateMbps: 4, maxLong: 1280, maxShort: 720 },
  saver: { fps: 30, maxBitrateMbps: 2.5, maxLong: 1280, maxShort: 720 },
};

export function migrateQuality({ stored, legacyPreset, savedPrefs } = {}) {
  if (QUALITY_IDS.includes(stored)) return stored;
  if (savedPrefs?.dataSaver === true) return 'saver';
  if (QUALITY_IDS.includes(legacyPreset)) return legacyPreset;
  return 'native';
}

export function loadQuality(savedPrefs) {
  let stored = null;
  let legacyPreset = null;
  try {
    stored = localStorage.getItem(QUALITY_KEY);
    legacyPreset = localStorage.getItem(LEGACY_PRESET_KEY);
  } catch {}
  const id = migrateQuality({ stored, legacyPreset, savedPrefs });
  try {
    localStorage.setItem(QUALITY_KEY, id);
    localStorage.removeItem(LEGACY_PRESET_KEY);
  } catch {}
  return id;
}

export function saveQuality(id) {
  if (!QUALITY_IDS.includes(id)) return;
  try {
    localStorage.setItem(QUALITY_KEY, id);
  } catch {}
}

export function qualityParams(id) {
  return { ...(QUALITY_IDS.includes(id) ? PARAMS[id] : PARAMS.native) };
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
