// The way of the sound and pictures that run now, for the page `Connection` of their device.

import { useSyncExternalStore } from 'react';

import type { CallPeer } from './peer.ts';
import { mediaPath } from './peer.ts';

export type MediaPath = { relay: string } | 'direct';

const paths = new Map<string, MediaPath>(); // by device
const listeners = new Set<() => void>();
const same = (a: MediaPath | undefined, b: MediaPath | null) => JSON.stringify(a ?? null) === JSON.stringify(b);

function put(device: string, path: MediaPath | null) {
  if (same(paths.get(device), path)) return;
  if (path) paths.set(device, path);
  else paths.delete(device);
  for (const tell of listeners) tell();
}

/** Looks every 3 s at the way of `peer` until the returned function is called. */
export function followMedia(device: string, peer: () => CallPeer | null): () => void {
  let over = false;
  const look = () => void peer()?.stats().then((report) => {
    if (!over && report) put(device, mediaPath(report.values() as Iterable<Record<string, unknown>>));
  });
  const timer = setInterval(look, 3000);
  look();
  return () => { over = true; clearInterval(timer); put(device, null); };
}

export function useMediaPath(device: string): MediaPath | null {
  return useSyncExternalStore((tell) => { listeners.add(tell); return () => listeners.delete(tell); }, () => paths.get(device) ?? null, () => null);
}
