// Every request that the window can cause, as one function each. A value that does not look right never
// reaches the host, and no text of an error repeats a value: one of them is a passkey.

import type { AskWhat, AvMode, CallMediaOut, CallName, FileInfo, HostCalls, Level, QrKind, ShareArea, Talk, Who } from '../shared/api.ts';

export interface HostCall {
  path: string;
  method: 'GET' | 'POST' | 'DELETE';
  body?: Record<string, unknown>;
  /** For what takes longer than the usual 10 s. */
  timeoutMs?: number;
}

export class InvalidCall extends Error {
  constructor() { super('Invalid request.'); }
}

function need(ok: boolean): asserts ok {
  if (!ok) throw new InvalidCall();
}

const ID = /^[0-9a-f]{16,32}$/;
const SERVER_ID = /^[a-z0-9][a-z0-9._-]{0,31}$/i;
const SESSION = /^[0-9A-Za-z_-]{1,63}$/;
const BASE64 = /^[A-Za-z0-9+/]{4,2048}={0,2}$/;
const THUMB = /^\/9j\/[A-Za-z0-9+/]*={0,2}$/;
const THUMB_MAX = 16_384; // of base64: 12 KiB of JPEG
const MIME = /^[a-z0-9.+/-]{3,100}$/;
const EMOJI_BYTES = 32;
/** A picture of a person in base64: a JPEG of at most 48 KB. */
const FACE = /^\/9j\/[A-Za-z0-9+/]+={0,2}$/;
const FACE_BASE64 = 65_536;

function id(value: unknown): string {
  need(typeof value === 'string' && ID.test(value));
  return value;
}

function serverId(value: unknown): string {
  need(typeof value === 'string' && SERVER_ID.test(value));
  return value;
}

function flag(value: unknown): boolean {
  need(typeof value === 'boolean');
  return value;
}

function text(value: unknown, max: number, min = 1): string {
  need(typeof value === 'string' && value.length <= max * 2 && !value.includes('\0'));
  const length = [...value].length;
  need(length >= min && length <= max);
  return value;
}

function whole(value: unknown, min: number, max: number): number {
  need(typeof value === 'number' && Number.isInteger(value) && value >= min && value <= max);
  return value;
}

function oneOf<T extends string>(value: unknown, list: readonly T[]): T {
  need(list.includes(value as T));
  return value as T;
}

function list<T>(value: unknown, max: number, each: (item: unknown) => T, min = 1): T[] {
  need(Array.isArray(value) && value.length >= min && value.length <= max);
  return value.map(each);
}

/** A place in a shared folder of another device: the host checks it again, and so does that device. */
const place = (value: unknown) => text(value, 4096, 0);

function file(value: unknown): string {
  const path = text(value, 4096);
  need(path.startsWith('/'));
  return path;
}

/** One emoji, or "" to take a reaction back; the host checks that it is one. */
function emoji(value: unknown): string {
  const one = text(value, EMOJI_BYTES, 0);
  need(Buffer.byteLength(one) <= EMOJI_BYTES);
  return one;
}

function fileInfo(value: unknown): Record<string, unknown> {
  need(typeof value === 'object' && value !== null);
  const { photo, w, h, thumb, mime } = value as Partial<FileInfo>;
  const out: Record<string, unknown> = { photo: flag(photo) };
  if (w !== undefined) out.w = whole(w, 1, 100_000);
  if (h !== undefined) out.h = whole(h, 1, 100_000);
  if (thumb !== undefined) {
    need(typeof thumb === 'string' && thumb.length <= THUMB_MAX && thumb.length % 4 === 0 && THUMB.test(thumb));
    out.thumb = thumb;
  }
  if (mime !== undefined) {
    need(typeof mime === 'string' && MIME.test(mime));
    out.mime = mime;
  }
  return out;
}

function signalOf(value: unknown): Record<string, unknown> {
  need(typeof value === 'object' && value !== null);
  const { sdp, ice } = value as { sdp?: { type?: unknown; sdp?: unknown }; ice?: { c?: unknown; mid?: unknown; line?: unknown } };
  if (sdp) return { sdp: { type: oneOf(sdp.type, ['offer', 'answer']), sdp: text(sdp.sdp, 60_000) } };
  need(typeof ice === 'object' && ice !== null);
  return { ice: { c: text(ice.c, 1000), mid: text(ice.mid, 16, 0), line: whole(ice.line, 0, 255) } };
}

const CALL_MODES = ['call', 'screen'] as const;
const WHATS = ['screen', 'control'] as const;
const LIVE_WANTS = ['view', 'control'] as const;
const SHARE_KINDS = ['screen', 'window'] as const;

const mediaBody = (path: string, media: CallMediaOut) => {
  need(typeof media === 'object' && media !== null);
  const { mic, cam, screen, w, h, area, what } = media;
  return hub(path, {
    mic: flag(mic), cam: flag(cam), screen: flag(screen),
    ...(w === undefined ? {} : { w: whole(w, 0, 32768) }), ...(h === undefined ? {} : { h: whole(h, 0, 32768) }),
    ...(area === undefined ? {} : { area: areaOf(area) }), ...(what === undefined ? {} : { what: oneOf(what, SHARE_KINDS) }),
  });
};

function areaOf(value: ShareArea): Record<string, number> {
  const out: Record<string, number> = {};
  for (const key of ['x', 'y', 'w', 'h', 'tw', 'th'] as const) out[key] = whole(value[key], 0, 65535);
  return out;
}

interface Display { bounds: { x: number; y: number; width: number; height: number }; scaleFactor: number }

/** The one screen of several that has the shared size, within the whole desktop; undefined: take all of it. */
export function shareArea(w: number, h: number, displays: Display[]): ShareArea | undefined {
  if (displays.length < 2) return undefined;
  const places = displays.map(({ bounds, scaleFactor: s }) => ({
    x: Math.round(bounds.x * s), y: Math.round(bounds.y * s), w: Math.round(bounds.width * s), h: Math.round(bounds.height * s),
  }));
  const same = places.filter((place) => Math.abs(place.w - w) <= 2 && Math.abs(place.h - h) <= 2);
  if (same.length !== 1) return undefined;
  const left = Math.min(...places.map((p) => p.x));
  const top = Math.min(...places.map((p) => p.y));
  const tw = Math.max(...places.map((p) => p.x + p.w)) - left;
  const th = Math.max(...places.map((p) => p.y + p.h)) - top;
  const [one] = same;
  return { x: one!.x - left, y: one!.y - top, w: one!.w, h: one!.h, tw, th };
}

const ASKS: readonly AskWhat[] = ['control', 'screen', 'folders'];
const TALKS: readonly Talk[] = ['ask', 'on', 'off'];
const LEVELS: readonly Level[] = ['read', 'add', 'full'];
const MODES: readonly AvMode[] = ['speaker', 'mic', 'camera'];
const WHO: readonly Who[] = ['everyone', 'paired', 'nobody'];
const CODES: readonly QrKind[] = ['f', 'd'];

const post = (path: string, body: Record<string, unknown> = {}, timeoutMs?: number): HostCall =>
  ({ path, method: 'POST', body, ...(timeoutMs ? { timeoutMs } : {}) });
const hub = (path: string, body?: Record<string, unknown>) => post(`/api/hub/${path}`, body);
const nearby = (path: string, body?: Record<string, unknown>) => post(`/api/nearby/${path}`, body);
const ofMessage = (path: string, contact: unknown, message: unknown, more: Record<string, unknown> = {}) =>
  hub(`chat/${path}`, { id: id(contact), message: id(message), ...more });

type Builders = { [K in keyof HostCalls]: (...values: Parameters<HostCalls[K]>) => HostCall };

const BUILDERS: Builders = {
  prompt: (prompt, accept) => hub('prompt', { id: id(prompt), accept: flag(accept) }),
  friendAsk: (device) => hub('friend', { id: id(device), op: 'ask' }),
  friendAccept: (key) => hub('friend', { key: id(key), op: 'accept' }),
  friendRefuse: (key) => hub('friend', { key: id(key), op: 'refuse' }),
  friendCancel: (key) => hub('friend', { key: id(key), op: 'cancel' }),
  friendEnd: (key) => hub('friend', { key: id(key), op: 'end' }),
  friendRemote: (key, on) => hub('friend', { key: id(key), op: 'remote', on: flag(on) }),

  chatOpen: (contact, limit) => hub('chat/open', {
    id: contact === '' ? '' : id(contact), ...(limit === undefined ? {} : { limit: whole(limit, 100, 1000) }),
  }),
  chatSend: (contact, words, reply) => hub('chat/send', {
    id: id(contact), text: text(words, 4000), ...(reply === undefined ? {} : { reply: id(reply) }),
  }),
  chatFile: (contact, path, words, info) =>
    hub('chat/file', { id: id(contact), path: file(path), text: text(words, 1000, 0), ...fileInfo(info) }),
  chatAsk: (contact, what) => hub('chat/ask', { id: id(contact), what: oneOf(what, ASKS) }),
  chatReact: (contact, message, reaction) => ofMessage('react', contact, message, { emoji: emoji(reaction) }),
  chatRemove: (contact, message) => ofMessage('remove', contact, message),
  chatFetch: (contact, message) => ofMessage('fetch', contact, message),
  chatFetchStop: (contact, message) => ofMessage('fetch-stop', contact, message),
  chatFetchPause: (contact, message) => ofMessage('fetch-pause', contact, message),
  chatFetchGo: (contact, message) => ofMessage('fetch-go', contact, message),
  chatSave: (contact, message) => ofMessage('save', contact, message),
  chatRecord: (contact, on, send) => hub('chat/record', { id: id(contact), on: flag(on), send: flag(send) }),
  chatPlay: (contact, message, on) => ofMessage('play', contact, message, { on: flag(on) }),
  chatTalk: (contact, talk) => hub('chat/talk', { id: id(contact), talk: oneOf(talk, TALKS) }),
  chatClear: (device) => hub('chat/clear', { id: id(device) }),
  chatBlock: (device, on) => hub(flag(on) ? 'chat/block' : 'chat/unblock', { id: id(device) }),

  remoteOpen: (device, use) => hub('remote/open', { id: id(device), use: oneOf(use, ['remote', 'gamepad']) }),
  remoteEvents: (device, packets) => hub('remote/events', {
    id: id(device),
    packets: list(packets, 64, (packet) => {
      need(typeof packet === 'string' && BASE64.test(packet));
      return packet;
    }),
  }),
  remoteClose: (device) => hub('remote/close', { id: id(device) }),
  remoteStop: (device) => hub('remote/stop', { id: id(device) }),

  folderBrowse: (device) => hub('folder/browse', { device: id(device) }),
  folderList: (share, path, after) => hub('folder/list', {
    share: id(share), path: place(path), ...(after === undefined ? {} : { after: place(after) }),
  }),
  folderPut: (share, path, files) => hub('folder/put', { share: id(share), path: place(path), files: list(files, 64, file) }),
  folderGet: (share, path) => hub('folder/get', { share: id(share), path: place(path) }),
  folderDelete: (share, path, recursive) => hub('folder/delete', { share: id(share), path: place(path), recursive: flag(recursive) }),
  folderRename: (share, path, to) => hub('folder/rename', { share: id(share), path: place(path), to: place(to) }),
  folderMkdir: (share, path) => hub('folder/mkdir', { share: id(share), path: place(path) }),
  folderCancel: () => hub('folder/cancel'),
  // Seen by no device until one is ticked.
  shareAdd: (path, name) => hub('folder/add', { path: file(path), name: text(name, 48), level: 'read' }),
  shareLevel: (share, level) => hub('folder/edit', { id: id(share), level: oneOf(level, LEVELS) }),
  shareDevices: (share, devices) => hub('folder/edit', { id: id(share), devices: list(devices, 64, id, 0) }),
  shareRemove: (share) => hub('folder/remove', { id: id(share) }),

  avStart: (device, mode) => hub('av/start', { id: id(device), mode: oneOf(mode, MODES) }),
  avStop: (channel) => hub('av/stop', { channel: id(channel) }),
  avMute: (channel, on) => hub('av/mute', { channel: id(channel), on: flag(on) }),
  avVolume: (channel, level) => hub('av/volume', { channel: id(channel), level: whole(level, 0, 100) }),
  avAll: (channel, on) => hub('av/all', { channel: id(channel), on: flag(on) }),
  avCamera: (channel, facing, torch) => hub('av/camera', {
    channel: id(channel), facing: oneOf(facing, ['front', 'back']), torch: flag(torch),
  }),

  castStart: (devices, what) => hub('cast/start', { devices: list(devices, 5, id), what: text(what, 4096) }),
  castCommand: (command, pos) => hub('cast/cmd', {
    do: oneOf(command, ['play', 'pause', 'seek']),
    ...(command === 'seek' ? { pos: whole(pos, 0, 2 ** 48) } : {}),
  }),
  castAdd: (device) => hub('cast/add', { device: id(device) }),
  castDrop: (device) => hub('cast/drop', { device: id(device) }),
  castStop: (channel) => hub('cast/stop', channel === undefined ? {} : { channel: id(channel) }),

  walkieOn: (on) => hub('walkie/on', { on: flag(on) }),
  walkieScan: () => hub('walkie/scan'),
  walkieCallsign: (name) => hub('walkie/callsign', { name: text(name, 16, 0) }),
  walkieCreate: (name, locked) => hub('walkie/create', { name: text(name, 24), locked: flag(locked ?? false) }),
  walkieLock: (on) => hub('walkie/lock', { on: flag(on) }),
  walkieJoin: (device, channel) => hub('walkie/join', { device: id(device), channel: id(channel) }),
  walkieInvite: (device) => hub('walkie/invite', { device: id(device) }),
  walkieKick: (member) => hub('walkie/kick', { member: whole(member, 1, 64) }),
  walkieLeave: () => hub('walkie/leave'),
  walkieTalk: (on) => hub('walkie/talk', { on: flag(on) }),

  callStart: (contact, mode) => hub('call/start', { contact: id(contact), ...(mode === undefined ? {} : { mode: oneOf(mode, CALL_MODES) }) }),
  callAsk: (what) => hub('call/ask', { what: oneOf(what, WHATS) }),
  callSay: (what, yes) => hub('call/say', { what: oneOf(what, WHATS), yes: flag(yes) }),
  callStop: (what) => hub('call/stop', { what: oneOf(what, WHATS) }),
  callTake: () => hub('call/take'),
  callDecline: () => hub('call/decline'),
  callEnd: () => hub('call/end'),
  callSignal: (signal) => hub('call/signal', signalOf(signal)),
  callMedia: (media) => mediaBody('call/media', media),

  liveStart: (contact, want) => hub('live/start', { contact: id(contact), ...(want === undefined ? {} : { want: oneOf(want, LIVE_WANTS) }) }),
  liveAsk: (what) => hub('live/ask', { what: oneOf(what, WHATS) }),
  liveSay: (what, yes) => hub('live/say', { what: oneOf(what, WHATS), yes: flag(yes) }),
  liveStop: (what) => hub('live/stop', { what: oneOf(what, WHATS) }),
  liveTake: () => hub('live/take'),
  liveDecline: () => hub('live/decline'),
  liveEnd: () => hub('live/end'),
  liveSignal: (signal) => hub('live/signal', signalOf(signal)),
  liveMedia: (media) => mediaBody('live/media', media),

  faceSet: (data) => {
    need(typeof data === 'string' && data.length <= FACE_BASE64 && FACE.test(data));
    return hub('face/set', { data });
  },
  faceClear: () => hub('face/clear'),

  canLook: (device) => hub('can/look', { id: id(device) }),
  transferAction: (action, tid) => hub(`transfers/${oneOf(action, ['pause', 'resume', 'cancel', 'again', 'remove', 'clear'])}`, tid ? { id: text(tid, 64) } : {}),
  folderLook: () => hub('folder/look'),
  chatSendPause: (contact, message) => ofMessage('send-pause', contact, message),
  chatSendGo: (contact, message) => ofMessage('send-go', contact, message),
  linkCancel: () => hub('link/cancel'),
  bluetooth: (on) => hub('link/bluetooth', { on: flag(on) }),
  bluetoothPower: () => hub('link/bluetooth-on'),

  screenShoot: (device) => hub('screen/shoot', { id: id(device) }),
  screenDrop: (channel) => hub('screen/drop', { channel: id(channel) }),

  nearbySend: (device, files) => nearby('send', { id: id(device), files: list(files, 1000, file) }),
  transferAnswer: (transfer, accept) => nearby('answer', { transfer: id(transfer), accept: flag(accept) }),
  transferCancel: (transfer) => nearby('cancel', { transfer: id(transfer) }),
  connect: (device) => nearby('connect', { id: id(device) }),
  copyControlUrl: (device) => nearby('connect', { id: id(device) }),
  accessAnswer: (access, accept) => nearby('access-answer', { access: id(access), accept: flag(accept) }),
  accessCancel: (access) => nearby('access-cancel', { access: id(access) }),
  pairAgain: (device) => nearby('pair', { id: id(device) }),
  unpair: (device) => nearby('unpair', { id: id(device) }),
  who: (who) => nearby('who', { who: oneOf(who, WHO) }),
  account: (user, passkey) => nearby('account', { user: text(user, 64), passkey: text(passkey, 128) }),
  accountRemove: () => nearby('account', { user: null }),
  accountLater: () => nearby('account', { later: true }),
  qrShow: (kind) => nearby('qr', { kind: oneOf(kind, CODES) }),
  qrHide: (kind) => nearby('qr-hide', { kind: oneOf(kind, CODES) }),

  nodeSet: (change) => {
    need(typeof change === 'object' && change !== null);
    const { on, relay, limit, monthGb } = change;
    need(on !== undefined || relay !== undefined || limit !== undefined || monthGb !== undefined);
    need(limit === undefined || [50, 200, 1000].includes(limit));
    need(monthGb === undefined || [50, 200, 500].includes(monthGb));
    return hub('node/set', {
      ...(on === undefined ? {} : { on: flag(on) }),
      ...(relay === undefined ? {} : { relay: flag(relay) }),
      ...(limit === undefined ? {} : { limit }),
      ...(monthGb === undefined ? {} : { monthGb }),
    });
  },
  nodeCheck: () => hub('node/check'),
  nodeClear: () => hub('node/clear'),
  nodeLog: (before) => hub('node/log', before === undefined ? {} : { before: whole(before, 0, Number.MAX_SAFE_INTEGER) }),
  nodeTraffic: () => hub('node/traffic'),

  netSet: (change) => {
    need(typeof change === 'object' && change !== null);
    const { on, relays } = change;
    need(on !== undefined || relays !== undefined);
    return hub('net/set', {
      ...(on === undefined ? {} : { on: flag(on) }),
      ...(relays === undefined ? {} : { relays: list(relays, 64, (url) => text(url, 300), 0) }),
    });
  },
  netFind: (user, code) => post('/api/hub/net/find', { user: text(user, 64), code: text(code, 40) }, 20_000),
  netCode: () => post('/api/hub/net/code', {}, 20_000),
  netOpen: (code) => post('/api/hub/net/open', { text: text(code, 1024) }, 20_000),

  serverAdd: (link) => {
    const value = text(link, 1024).trim();
    need(value.startsWith('lightsout://server?'));
    return hub('net/server-add', { link: value });
  },
  serverRemove: (server) => hub('net/server-remove', { id: serverId(server) }),
  serverFriends: (server, on) => hub('net/server-friends', { id: serverId(server), on: flag(on) }),
  serverPeople: (server) => hub('net/server-people', { id: serverId(server) }),
  serverInvite: (server, uses, days) => hub('net/server-invite', {
    id: serverId(server), uses: whole(uses, 1, 50), days: whole(days, 1, 90),
  }),
  serverUninvite: (server, code) => hub('net/server-uninvite', { id: serverId(server), code: text(code, 64) }),
  serverDrop: (server, device) => hub('net/server-drop', { id: serverId(server), device: id(device) }),

  directOn: (on) => post('/api/direct', { enabled: flag(on) }),
  directPort: (port) => post('/api/direct', { port: whole(port, 1024, 65535) }),
  directCode: () => post('/api/direct', { rotate: true }),
  disconnect: (session) => {
    need(typeof session === 'string' && SESSION.test(session));
    return { path: `/api/sessions/${session}`, method: 'DELETE' };
  },
  wake: (peer) => post('/api/wake', { peer: text(peer, 255) }, 20_000),
  updateCheck: () => post('/api/update/check', {}, 30_000),
  updateInstall: () => post('/api/update/install', {}, 30_000),
  updateAuto: (on) => post('/api/update/settings', { autoUpdate: flag(on) }),
};

/** The calls whose whole answer the page reads. */
const ANSWERED: readonly string[] = [
  'qrShow', 'netFind', 'netCode', 'netOpen', 'nodeLog', 'nodeTraffic',
  'serverAdd', 'serverPeople', 'serverInvite',
];

/** What of an answer goes to the page: the new session code and the like come with the status. */
export function shownAnswer(name: string, result: unknown): unknown {
  if (ANSWERED.includes(name)) return result;
  const { channel, transfer, pairing, ok } = result as Record<string, unknown>;
  return { channel, transfer, pairing, ok };
}

/** The first argument of a start of the app that is a Lightsout code. */
export const codeLink = (argv: readonly string[]): string =>
  argv.find((arg) => arg.startsWith('lightsout://') && arg.length <= 1024) ?? '';

/** The clipboard, when it holds a Lightsout code. */
export function codeFrom(clip: string): string {
  const code = clip.trim();
  if (!code.includes('lightsout://') || code.length > 1024) throw new Error('There is no Lightsout code in the clipboard.');
  return code;
}

export function isHostCall(name: unknown): name is keyof HostCalls {
  return typeof name === 'string' && Object.hasOwn(BUILDERS, name);
}

/** The request for a call by name. Throws for an unknown name and for a value that is not right. */
export function buildCall(name: CallName | string, values: unknown[]): HostCall {
  if (!isHostCall(name)) throw new InvalidCall();
  return (BUILDERS[name] as (...v: unknown[]) => HostCall)(...values);
}

const isActive = (state: string | undefined) => state === 'open' || state === 'ringing_out';

/** When the window may use microphone, camera and screen: its own page, while a call or live session is on. */
export function mayUseMedia(origin: string, permission: string, callState: string | undefined, liveState?: string | undefined): boolean {
  const own = origin === 'app://ghostdesk' || origin.startsWith('app://ghostdesk/');
  if (!own) return false;
  if (permission === 'media') return isActive(callState);
  // `display-capture` is what Electron asks before it hands a screen request to its own handler.
  if (permission === 'display-capture') return isActive(callState) || isActive(liveState);
  return false;
}

export const hubState = (since: number): HostCall =>
  ({ path: `/api/hub/state?since=${whole(since, 0, Number.MAX_SAFE_INTEGER)}`, method: 'GET', timeoutMs: 30_000 });
export const nearbyState = (looking: boolean): HostCall =>
  ({ path: looking ? '/api/nearby' : '/api/nearby?follow=1', method: 'GET' });
export const statusState = (): HostCall => ({ path: '/api/status', method: 'GET' });
export const peersState = (): HostCall => ({ path: '/api/peers', method: 'GET', timeoutMs: 10_000 });
export const mediaOf = (contact: unknown, message: unknown): HostCall =>
  ({ path: `/api/hub/chat/media/${id(contact)}/${id(message)}`, method: 'GET', timeoutMs: 20_000 });
export const faceOf = (person: unknown): HostCall =>
  ({ path: `/api/hub/face/${person === 'self' ? person : id(person)}`, method: 'GET' });
export const pictureOf = (channel: unknown): HostCall =>
  ({ path: `/api/hub/screen/picture/${id(channel)}`, method: 'GET', timeoutMs: 20_000 });
