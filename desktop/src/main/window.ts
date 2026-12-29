// The one window: where its page comes from, and everything it may not do.

import { existsSync, readdirSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { extname, join } from 'node:path';

import { BrowserWindow, app, protocol, session } from 'electron';
import type { DesktopCapturerSource } from 'electron';

import { mayUseMedia } from './calls.ts';

export const ORIGIN = 'app://ghostdesk';
const POLICY = [
  "default-src 'none'", "script-src 'self'", "style-src 'self'", "img-src 'self' blob: data:", "font-src 'self'",
  "media-src 'self' blob:",
  "connect-src 'none'", "base-uri 'none'", "form-action 'none'",
].join('; ');
const TYPES: Record<string, string> = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8',
  '.svg': 'image/svg+xml', '.png': 'image/png', '.woff2': 'font/woff2',
};

/** Before `app` is ready. */
export function claimScheme() {
  protocol.registerSchemesAsPrivileged([{ scheme: 'app', privileges: { standard: true, secure: true } }]);
}

/** Serves the files of `dir` and nothing else: a name that is not in the folder gets 404. */
export function serveInterface(dir: string) {
  const files = new Set(existsSync(dir) ? readdirSync(dir) : []);
  const headers = { 'Content-Security-Policy': POLICY, 'X-Content-Type-Options': 'nosniff', 'Referrer-Policy': 'no-referrer' };
  protocol.handle('app', async (request) => {
    const url = new URL(request.url);
    const name = url.pathname === '/' ? 'index.html' : url.pathname.slice(1);
    const type = TYPES[extname(name)];
    if (url.host !== 'ghostdesk' || request.method !== 'GET' || !type || !files.has(name)) {
      return new Response('', { status: 404, headers });
    }
    return new Response(new Uint8Array(await readFile(join(dir, name))), { headers: { ...headers, 'Content-Type': type } });
  });
}

/** For every page there could ever be. `callState` and `liveState` open media permissions only when active. */
export function lockDown(
  callState: () => string | undefined,
  liveState: () => string | undefined = () => undefined,
  takeShare: () => DesktopCapturerSource | null = () => null,
) {
  const may = (origin: string, permission: string) => mayUseMedia(origin, permission, callState(), liveState());
  session.defaultSession.setPermissionRequestHandler((_contents, permission, answer, details) => answer(may(details.requestingUrl, permission)));
  session.defaultSession.setPermissionCheckHandler((_contents, permission, origin) => may(origin, permission));
  session.defaultSession.setDisplayMediaRequestHandler((request, answer) => {
    const refuse = () => { try { answer({}); } catch {} };
    if (!may(request.securityOrigin, 'display-capture')) return refuse();
    const source = takeShare();
    if (!source) return refuse();
    answer({ video: source });
  });
  session.defaultSession.setDevicePermissionHandler(() => false);
  app.on('web-contents-created', (_event, contents) => {
    contents.setWindowOpenHandler(() => ({ action: 'deny' }));
    for (const name of ['will-navigate', 'will-redirect', 'will-attach-webview'] as const) {
      contents.on(name as 'will-navigate', (event) => event.preventDefault());
    }
  });
}

export function createWindow(preload: string): BrowserWindow {
  const window = new BrowserWindow({
    width: 1180,
    height: 760,
    minWidth: 420,
    minHeight: 640,
    backgroundColor: '#111113',
    title: 'Lightsout',
    show: false,
    autoHideMenuBar: true,
    webPreferences: {
      preload, contextIsolation: true, sandbox: true, nodeIntegration: false, webSecurity: true, webviewTag: false,
      spellcheck: false, navigateOnDragDrop: false, devTools: !app.isPackaged,
    },
  });
  window.removeMenu();
  window.once('ready-to-show', () => window.show());
  void window.loadURL(`${ORIGIN}/`);
  return window;
}
