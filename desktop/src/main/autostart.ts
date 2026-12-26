// Starting GhostDesk at login, as tr_panel_autostart_set_enabled of the Cairo panel does it: the user
// service where systemd knows it, else an entry in the desktop's autostart folder.

import { execFile } from 'node:child_process';
import { access, mkdir, readFile, rm, stat, writeFile } from 'node:fs/promises';
import { homedir } from 'node:os';
import { dirname, isAbsolute, join } from 'node:path';

export const UNIT = 'app-ghostdesk.service';
const INSTALLED = '/usr/bin/ghostdesk';

export interface RunResult { code: number; out: string }
export type Run = (program: string, args: string[]) => Promise<RunResult>;

const run: Run = (program, args) => new Promise((done) => {
  execFile(program, args, { timeout: 3000, maxBuffer: 4096 }, (error, out) => {
    const code = error ? (typeof error.code === 'number' ? error.code : -1) : 0;
    done({ code, out: String(out).trim() });
  });
});

type Unit = 'enabled' | 'disabled' | 'unavailable';

async function unitState(call: Run): Promise<Unit> {
  const { code, out } = await call('systemctl', ['--user', 'is-enabled', UNIT]);
  if (code === 0 && (out === 'enabled' || out === 'enabled-runtime')) return 'enabled';
  return ['disabled', 'static', 'indirect', 'masked', 'masked-runtime'].includes(out) ? 'disabled' : 'unavailable';
}

export function entryPath(env: NodeJS.ProcessEnv = process.env): string {
  const config = env.XDG_CONFIG_HOME && isAbsolute(env.XDG_CONFIG_HOME) ? env.XDG_CONFIG_HOME : join(homedir(), '.config');
  return join(config, 'autostart/ghostdesk.desktop');
}

async function entryEnabled(path: string): Promise<boolean> {
  if (!(await stat(path).catch(() => null))?.isFile()) return false;
  const text = await readFile(path, 'utf8').catch(() => '');
  return !/^(Hidden=true|X-GNOME-Autostart-enabled=false)/m.test(text);
}

export async function startsAtLogin(call: Run = run, path = entryPath()): Promise<boolean> {
  return await unitState(call) === 'enabled' || entryEnabled(path);
}

const failed = () => new Error('Starting at login could not be changed.');

export async function setStartAtLogin(on: boolean, call: Run = run, path = entryPath()): Promise<void> {
  const unit = await unitState(call);
  const service = async (action: string) => (await call('systemctl', ['--user', action, ...(action === 'daemon-reload' ? [] : [UNIT])])).code === 0;
  if (!on) {
    await rm(path, { force: true });
    if (unit === 'enabled' && !await service('disable')) throw failed();
    return;
  }
  if (unit !== 'unavailable') {
    await service('daemon-reload');
    if (!await service('reenable') && !await service('enable')) throw failed();
    await rm(path, { force: true });
    return;
  }
  const program = await access(INSTALLED).then(() => INSTALLED, () => 'ghostdesk');
  await mkdir(dirname(path), { recursive: true });
  await writeFile(path, `[Desktop Entry]\nType=Application\nName=GhostDesk\nExec=${program} up\nX-GNOME-Autostart-enabled=true\n`);
}
