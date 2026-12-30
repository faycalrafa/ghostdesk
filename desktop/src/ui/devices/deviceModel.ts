// What the device pages and the queue of requests show, as pure functions.

import type { Access, AppState, Device, HubState, NearbyDevice, NearbyState, Person, PersonRequest, Prompt, TailscalePeer, Thread, Transfer } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import type { IconName } from '../parts/Icon.tsx';
import { routeKey, shownName, sortDevices } from '../web.ts';

/** A device with what the two sources of the host say about it. */
export interface Known extends Device { removed: boolean; mismatch: boolean; lookalike: boolean; user: string }

const folded = (text: string) => text.toLowerCase();

export function knownDevices(hub: HubState | null, nearby: NearbyState | null): Known[] {
  const more = new Map((nearby?.devices ?? []).map((device): [string, NearbyDevice] => [device.id, device]));
  const own = nearby?.account?.user ?? '';
  return sortDevices(hub?.devices).map((device) => {
    const known = more.get(device.id);
    const user = known?.user ?? '';
    return {
      ...device,
      user,
      removed: Boolean(known?.removed),
      mismatch: Boolean(known?.mismatch),
      lookalike: device.relation === 'stranger' && user !== '' && folded(user) === folded(own),
    };
  });
}

/** The chat that a device leads to: that of the person whose device it is, else one of its own. */
export const contactOf = (threads: Thread[] | undefined, device: string): string =>
  threads?.find((thread) => thread.id === device || thread.devices.includes(device) || thread.ids?.includes(device))?.id ?? device;

export function peerStateLine(peer: TailscalePeer): string {
  const parts: string[] = [t('desk.peerReady')];
  if (peer.os) parts.push(peer.os);
  if (peer.networkPath === 'direct') parts.push(t('desk.peerPathDirect'));
  else if (peer.networkPath === 'relay') parts.push(t('desk.peerPathRelay'));
  else if (peer.networkPath) parts.push(peer.networkPath);
  if (typeof peer.latencyMs === 'number' && Number.isFinite(peer.latencyMs)) {
    parts.push(`${Math.round(peer.latencyMs)} ms`);
  }
  return parts.join(' · ');
}

function hostOf(value: string): string {
  const raw = value.trim();
  if (!raw) return '';
  if (raw.includes('://')) {
    try { return new URL(raw).hostname.replace(/\.$/, '').toLowerCase(); } catch { return ''; }
  }
  return raw.replace(/\.$/, '').toLowerCase();
}

function peerMatchesNearby(peer: TailscalePeer, devices: Known[], tailnetAddrs: Set<string>): boolean {
  const name = folded(peer.name.trim());
  const dns = folded(peer.dns.trim().replace(/\.$/, ''));
  const dnsFirst = dns.split('.')[0] ?? '';
  for (const device of devices) {
    const deviceName = folded(device.name.trim());
    if (deviceName && (deviceName === name || deviceName === dns || (dnsFirst !== '' && deviceName === dnsFirst))) return true;
  }
  const dnsHost = hostOf(peer.dns);
  const urlHost = hostOf(peer.url);
  if (dnsHost && tailnetAddrs.has(dnsHost)) return true;
  if (urlHost && tailnetAddrs.has(urlHost)) return true;
  return false;
}

/** Online Tailscale peers that are not already represented by a nearby device. */
export function tailscalePeers(peers: TailscalePeer[], devices: Known[], nearby: NearbyState | null): TailscalePeer[] {
  const tailnetAddrs = new Set<string>();
  for (const entry of nearby?.devices ?? []) {
    const addr = hostOf(entry.tailnetAddress);
    if (addr) tailnetAddrs.add(addr);
  }
  return peers.filter((peer) => peer.available === true && !peerMatchesNearby(peer, devices, tailnetAddrs));
}

/** A friend as one row: the devices of theirs that the host shows. */
export interface FriendRow { person: Person; title: string; devices: Known[]; online: boolean; way: string; unread: number }
/** Somebody nearby who is no friend; one row for the devices of one person. */
export interface StrangerRow { key: string; title: string; code: string; devices: Known[]; asked: boolean }
/** A request from here that waits; `device`: one of theirs that is listed now. */
export interface AskedRow { request: PersonRequest; device: Known | undefined }
export interface People { requests: PersonRequest[]; own: Known[]; friends: FriendRow[]; asked: AskedRow[]; strangers: StrangerRow[] }

export const personTitle = (entry: { user: string; name: string }) => shownName(entry.user || entry.name);

export const devicesOf = (person: Person, devices: Known[]): Known[] =>
  devices.filter((d) => person.devices.includes(d.id) || d.person === person.key);

/** Unread messages of a person's chats, whether they stand under the person or under a device. */
function unreadOf(person: Person, threads: Thread[]): number {
  const theirs = new Set([person.key, ...person.devices]);
  return threads.filter((thread) => !thread.blocked && [thread.id, ...thread.devices, ...thread.ids ?? []].some((id) => theirs.has(id)))
    .reduce((sum, thread) => sum + thread.unread, 0);
}

/** The people of the device list: who asks, my own devices, friends, and who else is near. */
export function peopleGroups({ hub, nearby }: Pick<AppState, 'hub' | 'nearby'>): People {
  const devices = knownDevices(hub, nearby);
  const requests = hub?.asked ?? [];
  const friends = (hub?.friends ?? []).map((person): FriendRow => {
    const theirs = devicesOf(person, devices);
    const unread = unreadOf(person, hub?.services.chat?.threads ?? []);
    return { person, title: personTitle(person), devices: theirs, online: person.online, way: friendWay(theirs), unread };
  }).sort((a, b) => Number(b.online) - Number(a.online) || a.title.localeCompare(b.title));
  const asked = (hub?.asks ?? []).map((request): AskedRow => {
    const theirs = devices.filter((d) => d.ask === 'sent' && (d.person === request.key || d.id === request.key));
    return { request, device: theirs.find((d) => d.online) ?? theirs[0] };
  });
  const listed = new Set(asked.map((row) => row.request.key));
  const strangers = new Map<string, StrangerRow>();
  for (const device of devices) {
    if (device.relation !== 'stranger' || device.ask === 'got') continue;
    const key = device.person || device.id;
    if (device.ask === 'sent' && (listed.has(key) || listed.has(device.id))) continue; // stands under Friends
    const row = strangers.get(key);
    if (row) row.devices.push(device);
    else {
      strangers.set(key, {
        key, title: shownName(device.user || device.name), code: device.user ? device.code : '', devices: [device], asked: device.ask === 'sent',
      });
    }
  }
  return { requests, own: devices.filter((d) => d.relation === 'own'), friends, asked, strangers: [...strangers.values()] };
}

export const deviceIcon = (device: { type: string; form?: string } | undefined): IconName =>
  (device?.form === 'tv' ? 'tv' : device?.type === 'phone' ? 'phone' : 'computer');

export const kindKey = (device: { type: string; form?: string }) =>
  (device.form === 'tv' ? 'hub.tv' : device.type === 'phone' ? 'hub.phone' : 'hub.computer');

/** The way to a device that is there, in words; '' when there is none to name. */
function wayOf(device: Known): string {
  if (!device.online) return '';
  if (device.through) return t('desk.through', { name: shownName(device.through) });
  if (device.route === 'relay') return t('desk.wayRelay');
  if (device.route === 'relay443') return t('desk.wayRelay443');
  const route = routeKey(device);
  return route && t(route);
}

/** The order in which one of a friend’s devices speaks for all of them (R10). */
const WAYS = ['lan', 'direct', 'tailnet', 'internet', 'relay', 'relay443', 'router', 'node', 'bluetooth'];

export function friendWay(devices: Known[]): string {
  const rank = (device: Known) => WAYS.indexOf(device.through ? 'node' : device.route ?? '');
  const best = devices.filter((device) => device.online && rank(device) >= 0).sort((a, b) => rank(a) - rank(b))[0];
  return best ? wayOf(best) : '';
}

export type OwnWay = 'lan' | 'tailnet' | 'internet' | 'bluetooth';

/** The ways by which this computer can be reached now. */
export function ownWays({ system, status, hub }: Pick<AppState, 'system' | 'status' | 'hub'>): OwnWay[] {
  const ways: [OwnWay, unknown][] = [
    ['lan', system?.addresses.length],
    ['tailnet', status?.url],
    ['internet', hub?.services.net?.state === 'ready'],
    ['bluetooth', hub?.ble?.on && hub.ble.state === 'ready'],
  ];
  return ways.filter(([, there]) => there).map(([way]) => way);
}

/** "Online · Bluetooth", or what is not right about the device. */
export function stateLine(device: Known): string {
  if (device.removed) return t('desk.removed');
  if (device.mismatch) return t('desk.mismatch');
  if (device.lookalike) return t('desk.lookalike');
  return [t(device.online ? 'hub.online' : 'hub.offline'), wayOf(device)].filter(Boolean).join(' · ');
}

export type Action = 'live' | 'screen' | 'control' | 'remote' | 'chat' | 'send' | 'folders' | 'av' | 'cast';
export interface ActionTile { action: Action; icon: IconName; label: string; enabled: boolean }

const TILES: Record<Action, [IconName, string]> = {
  live: ['screenShare', 'desk.seeLive'], screen: ['screen', 'desk.viewScreen'], control: ['control', 'desk.control'], remote: ['remote', 'hub.remote.title'],
  chat: ['chat', 'hub.chat.title'], send: ['send', 'desk.sendFiles'], folders: ['folder', 'hub.folders.title'],
  av: ['sound', 'hub.av.title'], cast: ['cast', 'hub.cast.title'],
};

/** The large buttons of a device, in the order of the phone app. A stranger can only be asked. */
export function deviceTiles(device: Known, services: HubState['services'] | undefined): ActionTile[] {
  const near = device.online && !device.removed;
  const trusted = device.relation !== 'stranger';
  const tile = (action: Action, shown: unknown, enabled = near): ActionTile[] => (shown
    ? [{ action, icon: TILES[action][0], label: t(TILES[action][1]), enabled }] : []);
  return [
    ...tile('screen', trusted && services?.screen),
    ...tile('live', trusted && services?.live),
    ...tile('control', device.type !== 'phone' || (trusted && services?.live)),
    ...tile('remote', trusted && services?.remote),
    ...tile('chat', device.relation !== 'own' && services?.chat, trusted || near),
    ...tile('send', true),
    ...tile('folders', trusted && services?.folder),
    ...tile('av', trusted && services?.av),
    ...tile('cast', trusted && services?.cast),
  ];
}

export type Ask =
  | { kind: 'prompt'; id: string; prompt: Prompt }
  | { kind: 'access'; id: string; access: Access }
  | { kind: 'files'; id: string; transfer: Transfer };

/** Everything that waits for an answer here. `order` is the order they were first seen in: a new one goes last. */
export function requestQueue({ hub, nearby }: Pick<AppState, 'hub' | 'nearby'>, order: string[]): Ask[] {
  const all: Ask[] = [
    ...(hub?.prompts ?? []).map((prompt): Ask => ({ kind: 'prompt', id: prompt.id, prompt })),
    ...(nearby?.access ?? []).filter((a) => a.incoming && a.state === 'waiting')
      .map((access): Ask => ({ kind: 'access', id: access.id, access })),
    ...(nearby?.transfers ?? []).filter((m) => m.incoming && m.state === 'waiting')
      .map((transfer): Ask => ({ kind: 'files', id: transfer.id, transfer })),
  ];
  const place = (ask: Ask) => (order.includes(ask.id) ? order.indexOf(ask.id) : order.length);
  return all.map((ask, i) => ({ ask, i })).sort((a, b) => place(a.ask) - place(b.ask) || a.i - b.i).map(({ ask }) => ask);
}

const SERVICES = ['chat', 'remote', 'walkie', 'folder', 'av', 'cast'];

export interface AskWords { title: string; info: string[]; warning: string; yes: string; no: string; icon: IconName }

/** A question of the walkie-talkie about joining the own channel: the callsign asked with, else null. */
function joinCallsign(service: string, args: string): string | null {
  if (service !== 'walkie') return null;
  try {
    const { op, callsign } = JSON.parse(args) as { op?: unknown; callsign?: unknown };
    return op === 'join' ? (typeof callsign === 'string' ? callsign : '') : null;
  } catch {
    return null;
  }
}

export function askWords(ask: Ask, nearby: NearbyState | null, size: (bytes: number) => string, channel = ''): AskWords {
  const words = { warning: '', yes: t('hub.allow'), no: t('hub.refuse') };
  if (ask.kind === 'prompt') {
    const { prompt } = ask;
    const name = shownName(prompt.name);
    const service = SERVICES.includes(prompt.service) ? t(`hub.service.${prompt.service}`) : prompt.service;
    const title = prompt.service === 'friend' ? t('hub.promptFriend', { name })
      : prompt.service === 'link' ? t('hub.promptLink', { name })
        : prompt.service === 'screen' ? t('hub.promptScreen', { name }) : t('hub.promptService', { service, name });
    const callsign = joinCallsign(prompt.service, prompt.args);
    const join = callsign === null ? null : { title: t('desk.wantsToJoin', { callsign: shownName(callsign || prompt.name), channel: shownName(channel) }), yes: t('desk.letIn') };
    return {
      ...words, title, icon: deviceIcon(prompt), no: prompt.service === 'chat' ? t('hub.chat.block') : words.no,
      info: [shownName(prompt.user), t(`hub.${prompt.relation}`), t('hub.code', { code: prompt.code })].filter(Boolean),
      ...join,
    };
  }
  const from = ask.kind === 'access' ? ask.access : ask.transfer;
  const name = shownName(from.name);
  const user = shownName(from.user);
  const paired = Boolean(nearby?.pairedDevices.some((device) => device.id === from.peerId));
  const own = nearby?.account?.user ?? '';
  const warning = !paired && user && folded(from.user) === folded(own) ? t('desk.lookalike') : '';
  const person = [user, t('hub.code', { code: from.code })].filter(Boolean);
  if (ask.kind === 'access') {
    return { ...words, warning, icon: deviceIcon(from), title: t('desk.askControl', { name }), info: person };
  }
  const { transfer } = ask;
  const file = shownName(transfer.file);
  const title = transfer.count === 1 ? t('desk.askFile', { name, file }) : t('desk.askFiles', { name, count: transfer.count });
  return { ...words, warning, icon: deviceIcon(from), title, yes: t('desk.accept'), info: [size(transfer.total), ...person] };
}

/** What a transfer or a request to control became, in one sentence. */
export function outcome(kind: 'transfer' | 'access', entry: { state: string; reason: string; incoming: boolean }): string {
  if (entry.state === 'done') return t(entry.incoming ? 'desk.savedInDownloads' : 'desk.sent');
  if (entry.state === 'cancelled' || entry.reason === 'cancelled') return t('desk.why.cancelled');
  const known = ['declined', 'timeout', 'busy', 'limit', 'space', 'hidden', 'invalid', 'storage', 'unreachable', 'identity', 'connection'];
  if (known.includes(entry.reason)) return t(`desk.why.${entry.reason}`);
  return t(kind === 'access' ? 'desk.why.access' : 'desk.why.transfer');
}
