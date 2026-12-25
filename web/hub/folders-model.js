// What the shared folders pages decide, without a document.

export const LEVELS = ['read', 'add', 'full'];
export const NAME_MAX = 48; // of a share, in characters
const UNITS = ['byte', 'kilobyte', 'megabyte', 'gigabyte', 'terabyte'];

// Folders first, then by name. The list of the host is left as it was: its last name asks for more.
export function sortEntries(entries, language = 'en') {
  const by = new Intl.Collator(language, { numeric: true, sensitivity: 'base' });
  return [...(entries ?? [])].sort((a, b) => Number(b.dir) - Number(a.dir) || by.compare(a.name, b.name));
}

export function joinPath(dir, name) {
  return dir ? `${dir}/${name}` : name;
}

// The steps of a path, each with the path that leads to it.
export function crumbs(path) {
  const parts = path ? path.split('/') : [];
  return parts.map((name, i) => ({ name, path: parts.slice(0, i + 1).join('/') }));
}

export function allowedActions(level) {
  const add = level === 'add' || level === 'full';
  const full = level === 'full';
  return { download: LEVELS.includes(level), upload: add, mkdir: add, rename: full, delete: full };
}

export function needsSecondTick(entries) {
  return entries.length > 1 || entries.some((entry) => entry.dir);
}

// A name of one file or folder; the host checks it again.
export function validName(name) {
  return Boolean(name) && name !== '.' && name !== '..' && !/[/\u0000-\u001f\u007f]/.test(name);
}

export function shareName(path) {
  return [...(path.split('/').filter(Boolean).pop() ?? '')].slice(0, NAME_MAX).join('');
}

// The answer of the host's chooser that was opened as number `n`: null while it is still open.
export function pickResult(pick, n) {
  if (!pick || pick.n !== n || pick.state === 'open') return null;
  const done = pick.state === 'done';
  return { path: done ? pick.path ?? '' : '', files: done ? pick.files ?? [] : [] };
}

export function formatSize(bytes, language = 'en') {
  let value = bytes;
  let unit = 0;
  while (value >= 1000 && unit < UNITS.length - 1) {
    value /= 1000;
    unit += 1;
  }
  return new Intl.NumberFormat(language, {
    style: 'unit', unit: UNITS[unit], unitDisplay: 'short', maximumFractionDigits: unit && value < 10 ? 1 : 0,
  }).format(value);
}
