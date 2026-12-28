// The entry of the app: loads the main process of the host's update when that one is newer, else its own.

import { readFileSync, realpathSync } from 'node:fs';
import { homedir } from 'node:os';
import { join } from 'node:path';

import { app } from 'electron';

import { pickApp } from './pick.ts';

/** `dir` is "" while the app runs its own code. */
export interface Loaded { dir: string; version: string; stale: boolean }

declare global {
  var lightsoutApp: Loaded | undefined;
}

function read(path: string): string | null {
  try {
    return readFileSync(path, 'utf8');
  } catch {
    return null;
  }
}

/** The folder of `gd_ota_base_dir`, in the same order. */
function otaDir(): string {
  const { GHOSTDESK_OTA_DIR: chosen, XDG_DATA_HOME: data } = process.env;
  return chosen || join(data || join(homedir(), '.local/share'), 'ghostdesk/ota');
}

// The path is made while running, so the bundler leaves the file out of this one.
const load = (dir: string) => { require(join(dir, 'dist/main.cjs')); };

function start() {
  const own = { version: app.getVersion(), electron: parseInt(process.versions.electron ?? '', 10) };
  const picked = app.isPackaged ? pickApp(own, read, otaDir()) : null;
  let stale = picked !== null && 'stale' in picked;
  if (picked && 'dir' in picked) {
    try {
      // The link `current` moves with the next update; this run stays with the folder it began with.
      const dir = realpathSync(picked.dir);
      globalThis.lightsoutApp = { dir, version: picked.version, stale: false };
      load(dir);
      return;
    } catch {
      stale = true;
    }
  }
  globalThis.lightsoutApp = { dir: '', version: own.version, stale };
  load(app.getAppPath());
}

start();
