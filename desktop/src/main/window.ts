// The one window: where its page comes from, and everything it may not do.

import { existsSync, readdirSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { extname, join } from 'node:path';

import { BrowserWindow, app, desktopCapturer, protocol, session } from 'electron';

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

/** For every page there could ever be. `callState` opens microphone, camera and screen, and nothing else. */
export function lockDown(callState: () => string | undefined) {
  const may = (origin: string, permission: string) => mayUseMedia(origin, permission, callState());
  session.defaultSession.setPermissionRequestHandler((_contents, permission, answer, details) => answer(may(details.requestingUrl, permission)));
  session.defaultSession.setPermissionCheckHandler((_contents, permission, origin) => may(origin, permission));
  // Under Wayland the portal of the desktop asks which screen or window.
  session.defaultSession.setDisplayMediaRequestHandler((request, answer) => {
    const refuse = () => { try { answer({}); } catch {} };
    if (!may(request.securityOrigin, 'media')) return refuse();
    desktopCapturer.getSources({ types: ['screen'], thumbnailSize: { width: 0, height: 0 } })
      .then(([source]) => (source ? answer({ video: source }) : refuse()), refuse);
  }, { useSystemPicker: true });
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
