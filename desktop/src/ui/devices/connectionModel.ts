import type { AppState, CanEntry, NetState } from '../../shared/api.ts';
import { shortWhen } from '../format.ts';
import { t } from '../i18n.ts';
import { shownName } from '../web.ts';
import { blockedWhy, reachOf } from './blocked.ts';
import type { Known } from './deviceModel.ts';

export interface ConnRow { label: string; value: string; code?: boolean }
export interface ConnGroup { title: string; rows: ConnRow[] }

function messageWay(device: Known | undefined, net: NetState | undefined): string {
  if (device?.online) return t('desk.waysStraight');
  const nodes = net?.directory?.caches ?? [];
  if (nodes.length > 0) return t('desk.waysNodes', { count: nodes.length });
  const relays = net?.relays ?? 0;
  if (relays > 0) return t('desk.waysNostr', { count: relays });
  return t('desk.waysWait');
}

export function connectionRows(
  device: Known | undefined,
  can: CanEntry | undefined,
  app: Pick<AppState, 'hub'>,
  media?: { relay: string } | 'direct' | null,
  /** Of this month, when the server is one's own. */
  usage = '',
): ConnGroup[] {
  const net = app.hub?.services.net;
  const groups: ConnGroup[] = [];
  if (!device?.online) {
    groups.push({ title: t('desk.now'), rows: [{ label: t('desk.connection'), value: device ? blockedWhy('live', device, can, reachOf(app, device.id)) ?? '' : t('desk.awayOnlyMessages') }] });
  } else {
    const ways = can?.ways ?? [];
    const current = ways[0];
    const now: ConnRow[] = [];
    const wayLabel = current?.kind ? t(`hub.route.${current.kind}`) : (device.route ? t(`hub.route.${device.route}`) : '');
    if (wayLabel) now.push({ label: t('desk.connectedBy'), value: wayLabel });
    if (current?.addr) now.push({ label: t('desk.theirAddress'), value: current.addr, code: true });
    if (current?.through || device.through) {
      const via = current?.code ? `${current.through} (${current.code})` : (current?.through || device.through || '');
      now.push({ label: t('desk.passedOnBy'), value: via });
    }
    if (can && can.rtt >= 0) now.push({ label: t('desk.answersIn'), value: `${can.rtt} ms` });
    if (current?.since && current.since > 0) {
      now.push({ label: t('desk.connectedSince'), value: shortWhen(current.since) });
    }
    if (can?.app) now.push({ label: t('desk.appVersion'), value: can.app, code: true });
    if (now.length) groups.push({ title: t('desk.now'), rows: now });
    if (ways.length > 1) {
      groups.push({
        title: t('desk.otherWays'),
        rows: ways.slice(1).map((w) => ({
          label: t(`hub.route.${w.kind}`),
          value: [w.addr, w.through ? t('desk.through', { name: shownName(w.through) }) : ''].filter(Boolean).join(' · '),
          code: Boolean(w.addr),
        })),
      });
    }
  }
  groups.push({ title: t('desk.whenAway'), rows: [{ label: t('desk.messagesGo'), value: messageWay(device, net) }] });
  const src = net?.directory?.source;
  const serverState = net?.directory?.state;
  const inUse = (!src || serverState === 'none' || serverState === 'off')
    ? t('desk.none')
    : [src.id.slice(0, 8), src.region, src.url].filter(Boolean).join(' · ');
  const link = net?.links?.find((l) => l.id === device?.id);
  const relayLabel = link?.way === 'relay443'
    ? t('desk.relay443', { id: src?.id.slice(0, 8) ?? t('desk.serverTitle') })
    : link?.way === 'relay'
      ? t('desk.relayUdp', { id: src?.id.slice(0, 8) ?? t('desk.serverTitle') })
      : t('desk.relayNotNeeded');
  const serverRows: ConnRow[] = [
    { label: t('desk.serverInUse'), value: inUse },
    { label: t('desk.relayForDevice'), value: relayLabel },
  ];
  if (usage) serverRows.push({ label: t('desk.usedThisMonth'), value: usage });
  const caches = net?.directory?.caches ?? [];
  const relays = net?.directory?.relays ?? [];
  if (caches.length) serverRows.push({ label: t('desk.messageNodes'), value: `${caches.length}${caches[0]?.rtt != null ? ` (${caches[0].rtt} ms)` : ''}` });
  if (relays.length) serverRows.push({ label: t('desk.relaysCount'), value: `${relays.length}${relays[0]?.rtt != null ? ` (${relays[0].rtt} ms)` : ''}` });
  groups.push({ title: t('desk.serverTitle'), rows: serverRows });
  if (media) {
    groups.push({
      title: t('desk.mediaPath'),
      rows: [{
        label: t('desk.mediaPath'),
        value: media === 'direct' ? t('desk.mediaDirect') : t('desk.mediaRelay', { address: media.relay }),
      }],
    });
  }
  return groups;
}

export function connectionText(groups: ConnGroup[]): string {
  return groups.flatMap((g) => g.rows.map((r) => `${r.label}: ${r.value}`)).join('\n');
}
