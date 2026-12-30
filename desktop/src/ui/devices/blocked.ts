import type { AppState, CanEntry } from '../../shared/api.ts';
import { day } from '../format.ts';
import { t } from '../i18n.ts';
import { shownName } from '../web.ts';
import type { Action, Known } from './deviceModel.ts';

export type Feature = Action | 'call';
export type Reach = 'normal' | 'no_relay' | 'month';

/** How a device that is away stands: it answered a knock, and neither a direct way nor a relay was found. */
export function reachOf(app: Pick<AppState, 'hub'>, id: string): { reach: Reach; date: string } {
  const net = app.hub?.services.net;
  if (!net?.knocked?.includes(id)) return { reach: 'normal', date: '' };
  const used = net.relay?.why === 'month' || net.relay?.why === 'server';
  const till = net.relay?.till ?? 0;
  return { reach: used ? 'month' : 'no_relay', date: used && till ? day(till < 1e12 ? till * 1000 : till) : '' };
}

export function blockedWhy(
  feature: Feature,
  device: Pick<Known, 'name' | 'type' | 'online' | 'route'> | undefined,
  can: CanEntry | undefined,
  { reach, date }: { reach: Reach; date: string } = { reach: 'normal', date: '' },
): string | null {
  const name = shownName(device?.name ?? '');
  if (!device?.online) {
    if (feature === 'chat') return null;
    if (reach === 'month') return t('desk.whyMonth', { name, date: date || '…' });
    if (reach === 'no_relay') return t('desk.whyNoRelay', { name });
    return t('desk.whyAway', { name });
  }
  const btOnly = device.route === 'bluetooth' && (!can?.ways.length || can.ways.every((w) => w.kind === 'bluetooth'));
  if (btOnly && (['screen', 'control', 'live', 'av', 'cast', 'call'] as Feature[]).includes(feature)) {
    return t('desk.whyBluetooth', { name });
  }
  if (can && !can.old && device.type === 'phone') {
    if (!can.control && (feature === 'control' || feature === 'remote')) return t('desk.whyControl', { name });
    if (!can.picture && feature === 'screen') return t('desk.whyPicture', { name });
    if (can.busy && (feature === 'live' || feature === 'control')) return t('desk.whyBusy', { name });
  }
  return null;
}
