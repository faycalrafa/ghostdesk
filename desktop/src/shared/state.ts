// What GhostDesk says about itself, as far as the window shows it. Field names are those of the host.

export type Relation = 'own' | 'friend' | 'stranger';
export type Level = 'read' | 'add' | 'full';
export type AvMode = 'speaker' | 'mic' | 'camera';
export type Who = 'everyone' | 'paired' | 'nobody';

export interface Device {
  id: string; code: string; name: string; type: string; form: string; relation: Relation;
  online: boolean; remote: boolean; route: string;
  /** Who passes on to it, or "". */
  through?: string;
  /** The key of its person ("" for none), and whether one of the two has asked to be friends. */
  person?: string; ask?: 'none' | 'sent' | 'got';
}
/** A friend. `key` is the person's id, or the device's when that person has no card; `old` then. */
export interface Person {
  key: string; user: string; name: string; code: string; online: boolean; remote: boolean; devices: string[]; old: boolean;
  /** The sha of their picture, "" without one; absent from a host before 3.2. */
  face?: string;
}
/** A request to be friends that waits: from them (`asked`) or from here (`asks`). */
export interface PersonRequest { key: string; user: string; name: string; code: string; at: number; face?: string }
/** One relay or caching node from the master server's directory. */
export interface DirNode {
  id: string; endpoint: string; region: string; caps: string[]; rtt: number | null; load: number; score: number;
}
/** The master server and the ranked relays and message nodes. */
export interface DirState {
  state: 'off' | 'looking' | 'ready' | 'none';
  source: { id: string; url: string; region: string } | null;
  masters: { id: string; region: string; tier: number; up: boolean }[];
  relays: DirNode[];
  caches: DirNode[];
  at: number;
}
/** One user-added or friend-named server (R22/R23). */
export interface ServerState {
  id: string;
  url: string;
  apiUrl: string;
  region: string;
  by: string;
  friends: boolean;
  role: '' | 'owner' | 'own' | 'friend' | 'guest' | 'public';
  state: 'up' | 'off' | 'private' | 'month';
  retryAt: number;
  limitTill?: number;
}
/** Relay state from `services.net.relay`. */
export interface NetRelayState {
  state: 'off' | 'ready' | 'lost' | 'refused';
  tunnel: boolean;
  why: '' | 'month' | 'allocations' | 'server';
  till: number;
}
export interface ServerPerson { device: string; bytes: number; seen: number | string }
export interface ServerInvite { code: string; left: number; till: number }
export interface ServerPeopleState {
  own: ServerPerson[];
  friends: ServerPerson[];
  guests: ServerPerson[];
  invites: ServerInvite[];
  month: string;
  bytes: number;
  limit: number;
}
export interface ServerInviteAnswer { code: string; till: number; link?: string; rows?: string[] }
/** Reached over the Internet. `nat` "": not known. */
export interface NetState {
  on: boolean; state: 'off' | 'starting' | 'ready' | 'offline'; relays: number; dht: boolean;
  nat: '' | 'open' | 'steady' | 'changing'; relayList: string[];
  directory?: DirState;
  relay?: NetRelayState;
  links?: { id: string; way: 'direct' | 'relay' | 'relay443' }[];
  /** Devices that answered a knock in the last two minutes although no way to them was found. */
  knocked?: string[];
  servers?: ServerState[];
}
export interface Prompt {
  id: string; service: string; device: string; code: string; name: string; user: string; type: string;
  form: string; relation: Relation; args: string;
}
export type MessageState = 'waiting' | 'delivered' | 'seen' | 'new' | 'read';
export type Talk = 'ask' | 'on' | 'off';
export interface ChatFile {
  name: string; mime: string; size: number; sha?: string; w?: number; h?: number; ms?: number; thumb?: string;
  holder?: string;
  /** Only in the open conversation. */
  here?: boolean; saved?: boolean;
}
export type CallWhat = 'screen' | 'control';
export type ShareKind = 'screen' | 'window';
export type LiveWant = 'view' | 'control';
export interface CallMedia { mic: boolean; cam: boolean; screen: boolean; w: number; h: number; what?: ShareKind }
/** One description or candidate of the other side; `n` only grows. */
export interface CallSignal {
  n: number; type: 'sdp' | 'ice';
  sdp?: { type: 'offer' | 'answer'; sdp: string };
  ice?: { c: string; mid: string; line: number };
}
export interface Call {
  state: 'idle' | 'ringing_out' | 'ringing_in' | 'open';
  id: string; mode: 'call' | 'screen'; contact: string; name: string; device: string; incoming: boolean;
  /** The question of the other side and this side's, while they wait: 'screen', 'control' or ''. */
  ask: CallWhat | ''; asked: CallWhat | '';
  /** Control: they may control this computer; this side may control theirs. */
  given: boolean; got: boolean;
  /** Grow with each "no" to a question of this side, and each wish to end this side's sharing. */
  refused: number; stops: number;
  /** Milliseconds since 1970: of the ringing, then of the opening. */
  since: number;
  media: CallMedia; theirs: CallMedia;
  /** Of the last end, only while idle. */
  why: string;
  /** Still looked for over the Internet, before it can ring. */
  looking?: boolean;
  relay?: { addr: string }[];
  ice: unknown[]; seq: number; signals: CallSignal[];
}
export interface Live extends Call { want?: LiveWant }
export interface ChatMessage {
  id: string; out: boolean; text: string; at: number; state: MessageState;
  /** Absent for a text. */
  kind?: 'file' | 'voice' | 'react' | 'ask' | 'call';
  /** Of a call: how long it was open (0: never), and why it ended. */
  ms?: number; why?: string;
  reply?: string; file?: ChatFile; gone?: boolean; lost?: boolean; held?: boolean;
  /** The reactions to it, in the open conversation; "" for none. */
  mine?: string; theirs?: string;
}
/** A person, or a device without a card; `devices` are those in reach. */
export interface Thread {
  id: string; name: string; unread: number; blocked: boolean; talk: Talk; online: boolean; devices: string[]; face?: string;
  /** The contact and every device known to be it, in reach or not. */
  ids?: string[];
  v2: boolean; last: ChatMessage | null;
}
export interface Fetch {
  message: string; done: number; total: number; state: 'waiting' | 'running' | 'paused' | 'failed'; why: string;
  speed?: number;
  /** Who paused it: 'me', 'them' or ''. */
  by?: string;
  /** Its part was gone, so it began again. */
  again?: boolean;
}
/** A large file that another device fetches from here. */
export interface Sending {
  message: string; done: number; total: number; speed: number; state: 'waiting' | 'running' | 'paused'; by: string;
}
export interface Chat {
  threads: Thread[];
  open: { id: string; more: boolean; messages: ChatMessage[] };
  recording: { id: string; ms: number; level: number } | null;
  playing: { message: string; ms: number } | null;
  fetches: Fetch[];
  sends?: Sending[];
  /** False when this computer cannot record or play voice messages. */
  voice: boolean;
}
export interface RemoteSession {
  id: string; state: 'opening' | 'open' | 'closed'; why: string; text: boolean; pointer: boolean; nav: boolean;
  gamepad: boolean; need: string; untyped: number;
}
export interface Share { id: string; name: string; path: string; level: Level; devices: string[] }
export interface Entry { name: string; dir: boolean; size: number; mtime: number }
export interface Visit {
  device: string; state: 'opening' | 'open' | 'closed'; why: string;
  shares: { id: string; name: string; level: Level }[];
  share: string; path: string; entries: Entry[]; more: boolean; loading: boolean; working: boolean; note: string;
}
export interface FolderMove {
  op: 'put' | 'get'; name: string; done: number; total: number; left: number;
  state: 'running' | 'done' | 'failed' | 'cancelled'; why: string;
  speed?: number;
}
export interface Member {
  n: number; callsign: string; you: boolean;
  /** The device code of a stranger, in the owner's list only. */
  code?: string;
}
export interface WalkieChannel {
  id: string; name: string; owner: boolean; joining: boolean; members: Member[]; floor: number; talking: boolean;
  level: number;
  /** The contact of a live talk from a chat; "" for a channel. */
  direct?: string;
  /** The owner is asked before someone joins. */
  locked?: boolean;
}
export interface FoundChannel { device: string; channel: string; name: string; owner: string; count: number; locked?: boolean }
export interface Walkie {
  on: boolean; callsign: string; channel: WalkieChannel | null; channels: FoundChannel[]; note: string;
  /** Whose channel was last asked to join. */
  by?: string;
}
export interface AvSession {
  channel: string; id: string; name: string; mode: AvMode; state: 'opening' | 'open' | 'closed'; why: string;
  muted: boolean; volume: number; all: boolean; facing: 'front' | 'back'; torch: boolean;
}
export interface Receiver { id: string; name: string; state: string; why: string; error: string }
export interface Cast {
  phase: 'idle' | 'opening' | 'casting' | 'ended' | 'failed'; why: string; error: string; title: string; kind: string;
  live: boolean; playing: boolean; pos: number; dur: number; receivers: Receiver[];
  playing_here: { channel: string; name: string; title: string }[];
}
export interface Shot {
  id: string; channel: string; state: 'asking' | 'loading' | 'ready' | 'failed'; why: string;
  width: number; height: number; done: number; bytes: number;
}
/** One event of the node; `device` is a device code. */
export interface NodeLine { at: number; ev: string; job?: string; device?: string; why?: string; size?: number }
export type NodeLimit = 50 | 200 | 1000;
export type NodeMonth = 50 | 200 | 500;
/** One item of the self-test of this computer as a relay or message node. */
export interface CheckItem { id: string; ok: boolean; value: string }
/** The last self-test of this computer, or the one that runs now. */
export interface NodeCheckState {
  state: 'none' | 'running' | 'done';
  at: number;
  tier: 'full' | 'cache' | 'none';
  wan: boolean;
  items: CheckItem[];
}
/** One item carried live or recently ended by this computer as a node or relay. */
export interface TrafficRow {
  id: string | number;
  kind: 'relay' | 'keep' | 'deliver' | 'pass' | (string & {});
  peer: { name: string; code: string };
  other: { name: string; code: string } | null;
  content: 'message' | 'stream' | (string & {});
  via: 'relay' | 'lan' | 'tailnet' | 'bluetooth' | 'internet' | 'master' | (string & {});
  link: string;
  in: number;
  out: number;
  status: 'active' | 'waiting' | 'delivered' | 'refused' | 'expired' | 'ended' | (string & {});
  since: number;
}
/** `limit` in MiB, `used` in bytes; `log`: the last 100, oldest first. */
export interface NodeState {
  on: boolean; limit: NodeLimit; used: number; jobs: number; mine: number; done: number;
  nodes: { id: string; name: string; online: boolean }[];
  log: NodeLine[];
  chores?: { cache: { on: boolean; allowed: boolean }; relay: { on: boolean; allowed: boolean } };
  check?: NodeCheckState;
  listed?: { relay: boolean; cache: boolean; score: number | null };
  monthGb?: NodeMonth;
  monthUsed?: number;
}
/** A send to the clipboard of an own device; finished ones stay for 10 s. */
export interface ClipSend { id: string; device: string; state: 'sending' | 'done' | 'failed'; why: string }
export interface CanWay { kind: string; addr: string; through: string; code: string; since: number; relay?: string }
export interface CanEntry {
  id: string; app: string; control: boolean; picture: boolean; live: boolean; busy: boolean; old: boolean;
  rtt: number; at: number; ways: CanWay[];
}
export interface TransferEntry {
  id: string; kind: 'chat' | 'send' | 'folder'; out: boolean; peer: string; name: string;
  count: number; size: number; done: number; speed?: number;
  state: 'running' | 'waiting' | 'paused' | 'done' | 'failed' | 'cancelled';
  by: string; why: string; at: number; end: number; here?: boolean;
}
export interface Services {
  can?: { devices: CanEntry[] };
  transfers?: { list: TransferEntry[] };
  clip?: { sends: ClipSend[] };
  node?: NodeState;
  net?: NetState;
  chat?: Chat;
  call?: Call;
  live?: Live;
  remote?: { unavailable?: string; controllers: { id: string; name: string }[]; sessions: RemoteSession[] };
  folder?: { shares: Share[]; visit: Visit | null; transfer: FolderMove | null; from?: { id: string; folders: string[]; online: boolean }[] };
  walkie?: Walkie;
  av?: { sessions: AvSession[]; playing: AvSession[] };
  cast?: Cast;
  link?: { state: string; device: string; name: string; hosting: boolean; why: string };
  screen?: { shots: Shot[] };
}
export interface HubState {
  version: number;
  self: { name: string; code: string; face?: string };
  devices: Device[];
  friends?: Person[];
  asked?: PersonRequest[];
  asks?: PersonRequest[];
  prompts: Prompt[];
  services: Services;
  ble?: { state: string; on: boolean };
}

export interface NearbyDevice {
  id: string; name: string; type: string; code: string; via: string; paired: boolean; user: string; address: string;
  tailnetAddress: string; mismatch: boolean; removed: boolean;
}
export interface Transfer {
  id: string; incoming: boolean; name: string; peerId: string; user: string; type: string; code: string; via: string;
  file: string; count: number; total: number; done: number; state: string; reason: string;
}
/** A request to control a computer. The address that carries the permission stays in the main process. */
export interface Access {
  id: string; peerId: string; code: string; name: string; user: string; type: string; incoming: boolean;
  state: 'waiting' | 'granted' | 'refused' | 'failed'; reason: string;
}
export interface NearbyState {
  visible: boolean; name: string; code: string; account: { user: string } | null; suggestedUser: string;
  setupDone: boolean; who: Who;
  pairedDevices: { id: string; code: string; name: string; user: string; type: string; since: number }[];
  pairing: { id: string; peerId: string; name: string; state: string; reason: string } | null;
  devices: NearbyDevice[]; transfers: Transfer[]; access: Access[];
}

export interface HostSession {
  id: string; clientIp?: string; deviceId?: string; direct: boolean; connectionState: string; width: number;
  height: number; fps: number; networkPath?: string;
}
export interface UpdateState {
  current: string; autoUpdate: boolean; state: string; available?: string; latest?: string; notes?: string;
  error?: string;
}
export interface StatusState {
  name: string; version: string; url: string; networkError: string; connections: number; sessions: HostSession[];
  displays: unknown[]; update: UpdateState;
  direct?: { enabled: boolean; port: number; token: string; error?: string };
  wakeablePeers?: { id: string; name: string; deviceType?: string; lastSeen?: string }[];
}

/** What the main process knows by itself. `stale`: the host's newer app needs a newer package. */
export interface SystemState { appVersion: string; addresses: string[]; startAtLogin: boolean; packaged: boolean; stale?: boolean; link?: string }

/** `down` while nothing answers, `refused` when the host does not take this computer's key. */
export type Connection = 'starting' | 'up' | 'down' | 'refused';

export interface TailscalePeer {
  id: string; name: string; dns: string; os: string; url: string; deviceType: string;
  available: boolean; canWake: boolean; viewing: boolean;
  latencyMs?: number; networkPath?: string; lastSeen?: string;
}

export interface AppState {
  connection: Connection;
  hub: HubState | null;
  nearby: NearbyState | null;
  status: StatusState | null;
  system: SystemState | null;
  peers: TailscalePeer[];
}
