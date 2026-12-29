// What the app does on this computer without the host: addresses, starting it, dialogs and the browser.

import { spawn } from 'node:child_process';
import { networkInterfaces } from 'node:os';

import type { HubState } from '../shared/api.ts';
import { linkParts } from '../shared/hub/chat-model.js';

const REPOSITORY = 'https://github.com/faycalrafa/ghostdesk';
export const PAGES = {
  repository: REPOSITORY,
  release: `${REPOSITORY}/releases/latest`,
  licence: `${REPOSITORY}/blob/main/LICENSE`,
  credits: `${REPOSITORY}/blob/main/THIRD_PARTY_LICENSES.md`,
} as const;

const VIRTUAL = /^(docker|br-|veth|virbr|vmnet|vboxnet|lxc|podman|cni)/;

function rank(name: string, address: string): number {
  if (VIRTUAL.test(name)) return 3;
  const [a = 0, b = 0] = address.split('.').map(Number);
  if (a === 100 && b >= 64 && b < 128) return 1; // Tailscale
  return a === 192 || a === 10 || (a === 172 && b >= 16 && b < 32) ? 0 : 2;
}

/** The IPv4 addresses of this computer, the ones of the local network first. */
export function ownAddresses(interfaces: NodeJS.Dict<{ address: string; family: string; internal: boolean }[]> = networkInterfaces()): string[] {
  const found = Object.entries(interfaces).flatMap(([name, list]) => (list ?? [])
    .filter((entry) => entry.family === 'IPv4' && !entry.internal)
    .map((entry) => ({ address: entry.address, rank: rank(name, entry.address) })));
  return [...new Set(found.sort((a, b) => a.rank - b.rank).map((entry) => entry.address))].slice(0, 8);
}

/** An address that may go to the browser, or null. */
export function webAddress(text: string): string | null {
  if (!URL.canParse(text)) return null;
  const url = new URL(text);
  return url.protocol === 'https:' || url.protocol === 'http:' ? url.href : null;
}

/** Address number `index` of a message, read from the state as the host sent it. */
export function linkOf(hub: HubState | null, message: unknown, index: unknown): string | null {
  const found = hub?.services.chat?.open.messages.find((entry) => entry.id === message);
  if (!found || !Number.isInteger(index)) return null;
  const links = linkParts(found.text).filter((part: { href?: string }) => part.href);
  return webAddress(links[index as number]?.href ?? '');
}

/** `ghostdesk up` or `stop`, without a shell. The host outlives this app. */
export function runHost(action: 'up' | 'stop'): Promise<void> {
  return new Promise((done, failed) => {
    const child = spawn('ghostdesk', [action], { detached: true, stdio: 'ignore' });
    child.once('error', () => failed(new Error('Lightsout is not installed on this computer.')));
    child.once('spawn', () => {
      child.unref();
      done();
    });
  });
}
