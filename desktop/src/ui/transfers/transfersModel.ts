import type { TransferEntry } from '../../shared/api.ts';
import { outcome } from '../devices/deviceModel.ts';
import { shortWhen, size } from '../format.ts';
import { language, t } from '../i18n.ts';

const RANK: Record<string, number> = { running: 0, waiting: 1, paused: 2 };

export function sortTransfers(list: TransferEntry[]): TransferEntry[] {
  return [...list].sort((a, b) => {
    const ra = RANK[a.state] ?? 3;
    const rb = RANK[b.state] ?? 3;
    if (ra !== rb) return ra - rb;
    return (b.end || b.at) - (a.end || a.at);
  });
}

export function runningCount(list: TransferEntry[]): number {
  return list.filter((e) => e.state === 'running' || e.state === 'waiting').length;
}

/** "2 min", "40 s": rounded up, so that it never says nothing is left. */
export function timeText(seconds: number): string {
  const [value, unit] = seconds >= 3600 ? [seconds / 3600, 'hour'] : seconds >= 60 ? [seconds / 60, 'minute'] : [seconds, 'second'];
  return new Intl.NumberFormat(language(), { style: 'unit', unit, unitDisplay: 'short' }).format(Math.max(1, Math.ceil(value)));
}

/** What stands under the name of a transfer. The time left comes only once a speed was measured for 3 s. */
export function transferLine(entry: TransferEntry, peer: string, now = Date.now()): string {
  const way = t(entry.out ? 'desk.sendingTo' : 'desk.fromName', { name: peer });
  const speed = entry.speed ?? 0;
  if (entry.state === 'running') {
    const left = speed > 0 && now - entry.at >= 3000 && entry.size > entry.done ? t('desk.timeLeft', { time: timeText((entry.size - entry.done) / speed) }) : '';
    return [way, `${size(entry.done)} / ${size(entry.size)}`, speed > 0 ? `${size(speed)}/s` : '', left].filter(Boolean).join(' · ');
  }
  if (entry.state === 'waiting') return t('desk.waitingFor', { name: peer });
  if (entry.state === 'paused') return entry.by === 'them' ? t('desk.pausedByThem', { name: peer }) : t('desk.pausedAt', { done: size(entry.done) });
  if (entry.state === 'done') return [way, t('desk.doneOn', { time: shortWhen(entry.end) })].join(' · ');
  if (entry.why === 'changed') return t('desk.fileChanged');
  if (entry.why === 'space') return t('desk.fetchSpace');
  if (entry.why === 'missing') return t('desk.lostMedia');
  return outcome('transfer', { state: entry.state, reason: entry.why, incoming: !entry.out });
}

/** Which buttons an entry has. A file that others fetch ends there; a folder transfer cannot pause. */
export function transferActions(entry: TransferEntry) {
  const live = ['running', 'waiting', 'paused'].includes(entry.state);
  const fetchedFromHere = entry.kind === 'chat' && entry.out;
  return {
    pause: live && entry.kind !== 'folder' && entry.by !== 'me' && (entry.state === 'running' || entry.by !== 'them'),
    resume: live && entry.kind !== 'folder' && entry.state === 'paused' && entry.by === 'me',
    cancel: live && !fetchedFromHere,
    again: (entry.state === 'failed' || entry.state === 'cancelled') && !fetchedFromHere && (entry.kind !== 'send' || entry.out),
    show: entry.state === 'done' && Boolean(entry.here),
    remove: !live,
  };
}
