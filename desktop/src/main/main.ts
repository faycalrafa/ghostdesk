// The main process: one window, one follower of the host, and the closed list of things the window may ask.

import { writeFile } from 'node:fs/promises';
import { homedir } from 'node:os';
import { basename, join } from 'node:path';

import { BrowserWindow, ClipboardItem, Menu, app, clipboard, desktopCapturer, dialog, ipcMain, shell, screen } from 'electron';
import type { IpcMainInvokeEvent } from 'electron';

import { CHANNEL } from '../shared/api.ts';
import type { AppState, Reply, SystemState } from '../shared/api.ts';
import { setStartAtLogin, startsAtLogin } from './autostart.ts';
import { buildCall, codeFrom, codeLink, faceOf, isHostCall, mediaOf, pictureOf, shareArea, shownAnswer } from './calls.ts';
import { clipSend } from './clip.ts';
import type { ClipPicture } from './clip.ts';
import { HostError, PICTURE_MAX, callHost, fetchFace, fetchMedia, fetchPicture, sendPhoto } from './host.ts';
import { createLeaving } from './leaving.ts';
import { ShareChoice } from './share.ts';
import { followState } from './state.ts';
import type { Follower } from './state.ts';
import { PAGES, linkOf, ownAddresses, runHost, webAddress } from './system.ts';
import { ORIGIN, claimScheme, createWindow, lockDown, serveInterface } from './window.ts';

/** Not `__dirname`: the bundler would write this computer's folder into it. */
const built = () => join(globalThis.lightsoutApp?.dir || app.getAppPath(), 'dist');

let window: BrowserWindow | null = null;
let follower: Follower | null = null;
let waiting = new Set<string>();
/** A call or live screen that this window takes part in: it ends when the window goes. */
let inCall = false;
let inLive = false;
const shares = new ShareChoice({
  getSources: (opts) => desktopCapturer.getSources(opts),
  ownId: () => window?.getMediaSourceId() ?? '',
});
/** A code that the app was started with, until the page took it. */
let link = codeLink(process.argv);
const leaving = createLeaving();

// Asking systemd starts a program, so the answer is kept for a minute.
let asked = { at: 0, answer: Promise.resolve(false) };
function atLogin(): Promise<boolean> {
  if (Date.now() - asked.at > 60_000) asked = { at: Date.now(), answer: startsAtLogin() };
  return asked.answer;
}

const system = async (): Promise<SystemState> => ({
  appVersion: globalThis.lightsoutApp?.version ?? app.getVersion(), stale: globalThis.lightsoutApp?.stale ?? false,
  addresses: ownAddresses(), startAtLogin: await atLogin(), packaged: app.isPackaged, ...(link ? { link } : {}),
});

function browse(address: string | null) {
  const url = address && webAddress(address);
  if (!url) throw new Error('This address cannot be opened.');
  void shell.openExternal(url);
}

/** The host shows a notice with buttons for each request; here the window only asks for a look. */
function attention(state: AppState) {
  const call = state.hub?.services.call;
  const live = state.hub?.services.live;
  const now = new Set([
    ...(call?.state === 'ringing_in' && call.mode === 'call' ? [call.id] : []),
    ...(live?.state === 'ringing_in' ? [live.id] : []),
    ...(state.hub?.prompts ?? []).map((prompt) => prompt.id),
    ...(state.nearby?.transfers ?? []).filter((t) => t.incoming && t.state === 'waiting').map((t) => t.id),
    ...(state.nearby?.access ?? []).filter((a) => a.incoming && a.state === 'waiting').map((a) => a.id),
  ]);
  const fresh = [...now].some((id) => !waiting.has(id));
  waiting = now;
  if (fresh && window && !window.isFocused()) window.flashFrame(true);
}

async function clipPicture(): Promise<ClipPicture | null> {
  for (const item of await clipboard.read()) {
    const type = (['image/png', 'image/jpeg'] as const).find((one) => item.types.includes(one));
    if (type) return { type, bytes: Buffer.from(await ((await item.getType(type)) as Blob).arrayBuffer()) };
  }
  return null;
}

const SYSTEM: Record<string, (...values: unknown[]) => unknown> = {
  clipSend: (id) => clipSend(id, {
    picture: clipPicture, text: () => clipboard.readText(), call: (call) => callHost(call), runtime: process.env.XDG_RUNTIME_DIR,
  }),
  pasteCode: async () => codeFrom(await clipboard.readText()),
  linkTaken: () => { link = ''; },
  startHost: () => runHost('up'),
  stopHost: () => runHost('stop'),
  startAtLogin: (on) => {
    if (typeof on !== 'boolean') throw new Error('Invalid request.');
    return setStartAtLogin(on).finally(() => { asked.at = 0; });
  },
  openLink: (message, index) => browse(linkOf(follower?.state.hub ?? null, message, index)),
  openPage: (page) => browse(typeof page === 'string' && Object.hasOwn(PAGES, page) ? PAGES[page as keyof typeof PAGES] : null),
  openPeer: (id) => {
    const peer = typeof id === 'string' ? follower?.state.peers.find((p) => p.id === id) : undefined;
    const url = peer ? webAddress(peer.url) : null;
    if (!url) throw new Error('This address cannot be opened.');
    browse(url);
  },
  copyPeerUrl: (id) => {
    const peer = typeof id === 'string' ? follower?.state.peers.find((p) => p.id === id) : undefined;
    const url = peer ? webAddress(peer.url) : null;
    if (!url) throw new Error('This address cannot be opened.');
    clipboard.writeText(url);
  },
  revealDownloads: () => shell.openPath(app.getPath('downloads')).then(() => undefined),
  // The host names the file of that entry; a path from the page is never opened.
  transferShow: async (id) => {
    if (typeof id !== 'string' || !/^[\w:]{1,48}$/.test(id)) throw new Error('Invalid request.');
    const { path } = await callHost({ method: 'POST', path: '/api/hub/transfers/show', body: { id } }) as { path?: string };
    if (typeof path === 'string' && path.startsWith('/')) shell.showItemInFolder(path);
  },
  shareSources: (kind) => {
    if (kind !== 'screen' && kind !== 'window') throw new Error('Invalid request.');
    return shares.sources(kind);
  },
  shareChoose: (id) => {
    if (typeof id !== 'string' || !id || id.length > 256 || !shares.choose(id)) throw new Error('Invalid request.');
  },
  restartApp: async () => {
    if (inCall || inLive) throw new Error('Lightsout is in a call.');
    await tidyUp();
    app.relaunch();
    app.exit(0);
  },
};

/** Where the shared screen is: only this process knows the displays. */
function withArea(media: unknown): unknown {
  const { screen: shared, w, h, area: _theirs, ...rest } = (media ?? {}) as Record<string, unknown>;
  const area = shared === true && typeof w === 'number' && typeof h === 'number' ? shareArea(w, h, screen.getAllDisplays()) : undefined;
  return { ...rest, screen: shared, ...(w === undefined ? {} : { w }), ...(h === undefined ? {} : { h }), ...(area ? { area } : {}) };
}

async function answer(name: unknown, values: unknown[]): Promise<unknown> {
  if (typeof name === 'string' && Object.hasOwn(SYSTEM, name)) {
    const value = await SYSTEM[name]!(...values);
    follower?.refresh();
    return name === 'clipSend' || name === 'pasteCode' || name === 'shareSources' ? value : {};
  }
  if (!isHostCall(name)) throw new Error('Invalid request.');
  if (name === 'callMedia' || name === 'liveMedia') values = [withArea(values[0])];
  const result = await callHost(buildCall(name, values));
  leaving.note(name, values, result);
  if (name === 'connect') follower?.expect(String((result as { access?: unknown }).access), 'open');
  else if (name === 'copyControlUrl') follower?.expect(String((result as { access?: unknown }).access), 'copy');
  else if (!['remoteEvents', 'walkieScan', 'callSignal', 'callMedia', 'liveSignal', 'liveMedia'].includes(name)) follower?.refresh();
  return shownAnswer(name, result);
}

function bytesOf(value: unknown): Buffer {
  if (!(value instanceof Uint8Array) || value.length > PICTURE_MAX) throw new Error('Invalid request.');
  return Buffer.from(value.buffer, value.byteOffset, value.byteLength);
}

/** Only the page of this app is answered, and a failure becomes a sentence without details. */
function handle(channel: string, work: (...values: unknown[]) => unknown) {
  ipcMain.handle(channel, async (event: IpcMainInvokeEvent, ...values: unknown[]): Promise<Reply> => {
    if (event.sender !== window?.webContents || !event.senderFrame?.url.startsWith(`${ORIGIN}/`)) return { error: '' };
    try {
      return { value: await work(...values) };
    } catch (error) {
      return { error: error instanceof Error && (!(error instanceof HostError) || error.status) ? error.message : '' };
    }
  });
}

async function pick(properties: ('openFile' | 'openDirectory' | 'multiSelections')[]): Promise<string[]> {
  if (!window) return [];
  const chosen = await dialog.showOpenDialog(window, { properties, defaultPath: homedir() });
  return chosen.canceled ? [] : chosen.filePaths;
}

function answerWindow() {
  handle(CHANNEL.call, (name, ...values) => answer(name, values));
  handle(CHANNEL.ready, () => follower?.state);
  handle(CHANNEL.files, () => pick(['openFile', 'multiSelections']));
  handle(CHANNEL.folder, async () => (await pick(['openDirectory']))[0] ?? '');
  handle(CHANNEL.copy, (text) => {
    if (typeof text !== 'string' || text.length > 65_536) throw new Error('Invalid request.');
    return clipboard.writeText(text);
  });
  handle(CHANNEL.media, (contact, message) => fetchMedia(mediaOf(contact, message)));
  handle(CHANNEL.face, (person) => fetchFace(faceOf(person)));
  handle(CHANNEL.sendPhoto, async (contact, bytes, info) => {
    await sendPhoto(app.getPath('temp'), contact, bytes, info);
    follower?.refresh();
  });
  handle(CHANNEL.picture, (channel) => fetchPicture(pictureOf(channel)));
  handle(CHANNEL.copyPicture, (bytes) => {
    const picture = new Blob([new Uint8Array(bytesOf(bytes))], { type: 'image/png' });
    return clipboard.write([new ClipboardItem({ 'image/png': picture })]);
  });
  handle(CHANNEL.savePicture, async (bytes, name) => {
    const picture = bytesOf(bytes);
    if (!window || typeof name !== 'string') return false;
    const chosen = await dialog.showSaveDialog(window, {
      defaultPath: join(app.getPath('pictures'), basename(name.replace(/[\\/\p{Cc}]/gu, ' ')).slice(0, 120)),
      filters: [{ name: 'PNG', extensions: ['png'] }],
    });
    if (chosen.canceled || !chosen.filePath) return false;
    await writeFile(chosen.filePath, picture);
    return true;
  });
}

/** Ends what the window has begun. At most a second and a half: the host also ends most of it by itself. */
function tidyUp(): Promise<unknown> {
  const own: [string, ...unknown[]][] = [];
  if (inCall) own.push(['callEnd']);
  if (inLive) own.push(['liveEnd']);
  inCall = false;
  inLive = false;
  const all = [...leaving.take(), ...own].map(([name, ...values]) => callHost(buildCall(name, values)));
  return Promise.race([Promise.allSettled(all), new Promise((done) => { setTimeout(done, 1500); })]);
}

function open() {
  window = createWindow(join(built(), 'preload.cjs'));
  follower = followState({
    get: (call, signal) => callHost(call, { signal }),
    emit(state) {
      attention(state);
      const call = state.hub?.services.call?.state;
      const live = state.hub?.services.live?.state;
      const was = inCall || inLive;
      inCall = call === 'open' || call === 'ringing_out';
      inLive = live === 'open' || live === 'ringing_out';
      // Chromium lets a page hold its window back only after a gesture, and a call can be answered from the
      // notification without one: it is given here, so that closing always asks.
      if ((inCall || inLive) && !was && window && !window.isDestroyed()) void window.webContents.executeJavaScript('0', true).catch(() => {});
      if (window && !window.isDestroyed()) window.webContents.send(CHANNEL.state, state);
    },
    system,
    granted: (url, action) => {
      try {
        if (action === 'open') browse(url);
        else {
          const safe = webAddress(url);
          if (safe) clipboard.writeText(safe);
        }
      } catch {}
    },
  });
  window.on('hide', () => follower?.visible(false));
  window.on('minimize', () => follower?.visible(false));
  for (const name of ['show', 'restore', 'focus'] as const) window.on(name as 'show', () => follower?.visible(true));
  window.webContents.on('render-process-gone', () => void tidyUp().then(() => window?.reload()));
  window.on('focus', () => window?.flashFrame(false));
  window.on('closed', () => {
    follower?.stop();
    follower = null;
    window = null;
  });
}

// The profile keeps the folder of the app's old name: what the window stored there belongs to this app.
if (!app.commandLine.hasSwitch('user-data-dir')) app.setPath('userData', join(app.getPath('appData'), 'GhostDesk'));

if (app.requestSingleInstanceLock()) {
  app.enableSandbox();
  claimScheme();
  Menu.setApplicationMenu(null);
  app.on('second-instance', (_event, argv) => {
    link = codeLink(argv) || link;
    follower?.refresh();
    if (window?.isMinimized()) window.restore();
    window?.show();
    window?.focus();
  });
  app.on('window-all-closed', () => void tidyUp().then(() => app.quit()));
  void app.whenReady().then(() => {
    lockDown(
      () => follower?.state.hub?.services.call?.state,
      () => follower?.state.hub?.services.live?.state,
      () => shares.take() as Electron.DesktopCapturerSource | null,
    );
    serveInterface(join(built(), 'ui'));
    answerWindow();
    open();
  });
} else {
  app.quit();
}
