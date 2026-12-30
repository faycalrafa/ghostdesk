// The only way between the window and the main process. The window names one of these functions and
// sends plain values; the path, the key and the address of the host never reach it.

import type { AppState, AvMode, CallWhat, Level, LiveWant, NodeLimit, NodeLine, NodeMonth, ServerInviteAnswer, ServerPeopleState, ShareKind, Talk, TrafficRow, Who } from './state.ts';

export type * from './state.ts';

/** What a chat says is about to be asked. */
export type AskWhat = 'control' | 'screen' | 'folders';

type Done = Record<string, never>;

/** What a shown QR code is for: to become friends, or to join this account. */
export type QrKind = 'f' | 'd';

/** What the page knows of a file it sends in a chat; `thumb` is a small JPEG in base64. */
export interface FileInfo { photo: boolean; w?: number; h?: number; thumb?: string; mime?: string }
/** The same for a photo that the page made itself, with its caption. */
export interface PhotoInfo { text?: string; w?: number; h?: number; thumb?: string }

/** One description or candidate of this side of a call. */
export type CallSignalOut =
  | { sdp: { type: 'offer' | 'answer'; sdp: string } }
  | { ice: { c: string; mid: string; line: number } };
/** What this side of a call sends; `w` and `h`: the size of the shared screen. */
export interface CallMediaOut { mic: boolean; cam: boolean; screen: boolean; w?: number; h?: number; area?: ShareArea; what?: ShareKind }
/** A screen or window source offered for sharing. */
export interface ShareSource { id: string; name: string; picture: string }
/** Where the shared screen is on the whole desktop; the main process fills it in. */
export interface ShareArea { x: number; y: number; w: number; h: number; tw: number; th: number }

/** The functions of the host, with their values and what they answer. */
export interface HostCalls {
  prompt: (id: string, accept: boolean) => Done;
  friendAsk: (id: string) => Done;
  friendAccept: (key: string) => Done;
  friendRefuse: (key: string) => Done;
  friendCancel: (key: string) => Done;
  friendEnd: (key: string) => Done;
  friendRemote: (key: string, on: boolean) => Done;

  chatOpen: (id: string, limit?: number) => Done;
  chatSend: (id: string, text: string, reply?: string) => Done;
  chatFile: (id: string, path: string, text: string, info: FileInfo) => Done;
  chatAsk: (id: string, what: AskWhat) => Done;
  chatReact: (id: string, message: string, emoji: string) => Done;
  chatRemove: (id: string, message: string) => Done;
  chatFetch: (id: string, message: string) => Done;
  chatFetchStop: (id: string, message: string) => Done;
  chatFetchPause: (id: string, message: string) => Done;
  chatFetchGo: (id: string, message: string) => Done;
  chatSave: (id: string, message: string) => Done;
  chatRecord: (id: string, on: boolean, send: boolean) => Done;
  chatPlay: (id: string, message: string, on: boolean) => Done;
  chatTalk: (id: string, talk: Talk) => Done;
  chatClear: (id: string) => Done;
  chatBlock: (id: string, on: boolean) => Done;

  remoteOpen: (id: string, use: 'remote' | 'gamepad') => Done;
  remoteEvents: (id: string, packets: string[]) => Done;
  remoteClose: (id: string) => Done;
  remoteStop: (id: string) => Done;

  folderBrowse: (device: string) => Done;
  folderList: (share: string, path: string, after?: string) => Done;
  folderPut: (share: string, path: string, files: string[]) => Done;
  folderGet: (share: string, path: string) => Done;
  folderDelete: (share: string, path: string, recursive: boolean) => Done;
  folderRename: (share: string, path: string, to: string) => Done;
  folderMkdir: (share: string, path: string) => Done;
  folderCancel: () => Done;
  shareAdd: (path: string, name: string) => Done;
  shareLevel: (id: string, level: Level) => Done;
  shareDevices: (id: string, devices: string[]) => Done;
  shareRemove: (id: string) => Done;

  avStart: (id: string, mode: AvMode) => Done;
  avStop: (channel: string) => Done;
  avMute: (channel: string, on: boolean) => Done;
  avVolume: (channel: string, level: number) => Done;
  avAll: (channel: string, on: boolean) => Done;
  avCamera: (channel: string, facing: 'front' | 'back', torch: boolean) => Done;

  castStart: (devices: string[], what: string) => Done;
  castCommand: (command: 'play' | 'pause' | 'seek', pos?: number) => Done;
  castAdd: (device: string) => Done;
  castDrop: (device: string) => Done;
  castStop: (channel?: string) => Done;

  walkieOn: (on: boolean) => Done;
  walkieScan: () => Done;
  walkieCallsign: (name: string) => Done;
  walkieCreate: (name: string, locked?: boolean) => Done;
  walkieLock: (on: boolean) => Done;
  walkieJoin: (device: string, channel: string) => Done;
  walkieInvite: (device: string) => Done;
  walkieKick: (member: number) => Done;
  walkieLeave: () => Done;
  walkieTalk: (on: boolean) => Done;

  /** Mode 'screen': a look at an own device, without ringing. */
  callStart: (contact: string, mode?: 'call' | 'screen') => Done;
  callAsk: (what: CallWhat) => Done;
  callSay: (what: CallWhat, yes: boolean) => Done;
  callStop: (what: CallWhat) => Done;
  callTake: () => Done;
  callDecline: () => Done;
  callEnd: () => Done;
  callSignal: (signal: CallSignalOut) => Done;
  callMedia: (media: CallMediaOut) => Done;

  liveStart: (contact: string, want?: LiveWant) => Done;
  liveAsk: (what: CallWhat) => Done;
  liveSay: (what: CallWhat, yes: boolean) => Done;
  liveStop: (what: CallWhat) => Done;
  liveTake: () => Done;
  liveDecline: () => Done;
  liveEnd: () => Done;
  liveSignal: (signal: CallSignalOut) => Done;
  liveMedia: (media: CallMediaOut) => Done;

  canLook: (id: string) => Done;
  transferAction: (action: 'pause' | 'resume' | 'cancel' | 'again' | 'remove' | 'clear', id?: string) => Done;
  folderLook: () => Done;
  chatSendPause: (id: string, message: string) => Done;
  chatSendGo: (id: string, message: string) => Done;
  linkCancel: () => Done;
  bluetooth: (on: boolean) => Done;
  bluetoothPower: () => Done;

  screenShoot: (id: string) => { channel: string };
  screenDrop: (channel: string) => Done;

  nearbySend: (id: string, files: string[]) => { transfer: string };
  transferAnswer: (id: string, accept: boolean) => Done;
  transferCancel: (id: string) => Done;
  connect: (id: string) => { access: string };
  copyControlUrl: (id: string) => { access: string };
  accessAnswer: (id: string, accept: boolean) => Done;
  accessCancel: (id: string) => Done;
  pairAgain: (id: string) => { pairing: string };
  unpair: (id: string) => Done;
  who: (who: Who) => Done;
  account: (user: string, passkey: string) => Done;
  accountRemove: () => Done;
  accountLater: () => Done;
  /** `until` in Unix milliseconds; `rows` of 0 and 1 are the modules of the picture. */
  qrShow: (kind: QrKind) => { text: string; until: number; rows: string[] };
  qrHide: (kind: QrKind) => Done;

  nodeSet: (change: { on?: boolean; relay?: boolean; limit?: NodeLimit; monthGb?: NodeMonth }) => Done;
  /** Runs the self-test of this computer for relaying and keeping messages. */
  nodeCheck: () => Done;
  /** Deletes the jobs of strangers. */
  nodeClear: () => Done;
  /** Up to 100 lines, those before `before` (Unix milliseconds). */
  nodeLog: (before?: number) => { log: NodeLine[] };
  /** Live and recently ended traffic carried by this computer. */
  nodeTraffic: () => { rows: TrafficRow[]; rate: { in: number; out: number } };

  netSet: (change: { on?: boolean; relays?: string[] }) => Done;
  /** Looks for somebody by username and device code; takes up to 20 s. */
  netFind: (user: string, code: string) => { found: { id: string; name: string; user: string } };
  /** The text that finds this person (R13), and the rows of its QR picture. */
  netCode: () => { text: string; rows: string[] };
  /** Finds whom a code names; a friend code of a phone also asks them. Takes up to 18 s. */
  netOpen: (text: string) => { found: { id: string; name: string; user: string; relation: 'friend' | 'stranger' }; friends?: boolean };

  serverAdd: (link: string) => { id: string };
  serverRemove: (id: string) => Done;
  serverFriends: (id: string, on: boolean) => Done;
  serverPeople: (id: string) => ServerPeopleState;
  serverInvite: (id: string, uses: number, days: number) => ServerInviteAnswer;
  serverUninvite: (id: string, code: string) => Done;
  serverDrop: (id: string, device: string) => Done;

  /** The own picture: a JPEG of 256 × 256 in base64, at most 48 KB. */
  faceSet: (data: string) => Done;
  faceClear: () => Done;

  directOn: (on: boolean) => Done;
  directPort: (port: number) => Done;
  directCode: () => Done;
  disconnect: (session: string) => Done;
  wake: (peer: string) => Done;
  updateCheck: () => { ok: boolean };
  updateInstall: () => { ok: boolean };
  updateAuto: (on: boolean) => Done;
}

/** What the main process does without the host. */
export interface SystemCalls {
  /** The clipboard's text when it holds a Lightsout code. */
  pasteCode: () => string;
  /** The code that the app was started with (`system.link`) is on the screen. */
  linkTaken: () => void;
  startHost: () => void;
  stopHost: () => void;
  startAtLogin: (on: boolean) => void;
  /** Address number `index` in a message of the open conversation, as the main process received it. */
  openLink: (message: string, index: number) => void;
  openPage: (page: 'repository' | 'release' | 'licence' | 'credits') => void;
  openPeer: (id: string) => void;
  copyPeerUrl: (id: string) => void;
  revealDownloads: () => void;
  /** Shows the file of a finished transfer in the file manager. */
  transferShow: (id: string) => Done;
  /** Puts what is in this clipboard into that of an own device; `why`: nothing was sent. */
  clipSend: (id: string) => { send?: string; why?: 'empty' | 'large' };
  /** Starts the app again, so that it runs what an update brought. Not while in a call. */
  restartApp: () => void;
  /** Lists screens or windows available for sharing; Wayland returns the single portal pick. */
  shareSources: (kind: ShareKind) => ShareSource[];
  /** Keeps one source from the last `shareSources` call for the next display capture request. */
  shareChoose: (id: string) => void;
}

export type Calls = HostCalls & SystemCalls;
export type CallName = keyof Calls;
export type Answer<K extends CallName> = ReturnType<Calls[K]>;

export interface Bridge {
  call<K extends CallName>(name: K, ...values: Parameters<Calls[K]>): Promise<Answer<K>>;
  /** Gives the state now and at each change. Returns what ends it. */
  onState(fn: (state: AppState) => void): () => void;
  /** The paths that were chosen; empty when the window was closed. */
  pickFiles(): Promise<string[]>;
  pickFolder(): Promise<string>;
  /** The path of a file that was dropped on the window; empty when it has none. */
  pathOf(file: File): string;
  copy(text: string): Promise<void>;
  /** The bytes of a picture in a chat, at most 1 MiB. */
  media(contact: string, message: string): Promise<Uint8Array>;
  /** The picture of a person, a JPEG of at most 48 KB; `self`: the own one. */
  face(person: string): Promise<Uint8Array>;
  /** Sends a JPEG of at most 1 MiB that the page made. */
  sendPhoto(contact: string, bytes: Uint8Array, info: PhotoInfo): Promise<void>;
  /** The bytes of a picture that the host has ready. */
  picture(channel: string): Promise<Uint8Array>;
  copyPicture(bytes: Uint8Array): Promise<void>;
  /** False when the window for the place was closed. */
  savePicture(bytes: Uint8Array, name: string): Promise<boolean>;
}

/** Between preload and main; `error` is a sentence for the user. */
export type Reply = { value: unknown } | { error: string };

export const CHANNEL = {
  call: 'ghostdesk:call', state: 'ghostdesk:state', ready: 'ghostdesk:ready', files: 'ghostdesk:files',
  folder: 'ghostdesk:folder', copy: 'ghostdesk:copy', picture: 'ghostdesk:picture',
  copyPicture: 'ghostdesk:copy-picture', savePicture: 'ghostdesk:save-picture',
  media: 'ghostdesk:media', sendPhoto: 'ghostdesk:send-photo', face: 'ghostdesk:face',
} as const;
