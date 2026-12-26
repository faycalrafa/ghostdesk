// The window's side of the bridge, and the state as a React hook.

import { useSyncExternalStore } from 'react';

import type { AppState, Bridge } from '../shared/api.ts';

declare global {
  interface Window { ghostdesk: Bridge }
}

export const bridge = (): Bridge => window.ghostdesk;

let state: AppState = { connection: 'starting', hub: null, nearby: null, status: null, peers: [], system: null };
const listeners = new Set<() => void>();
let following = false;

function subscribe(listener: () => void) {
  listeners.add(listener);
  if (!following) {
    following = true;
    bridge().onState((next) => {
      state = next;
      for (const tell of listeners) tell();
    });
  }
  return () => { listeners.delete(listener); };
}

export const useAppState = () => useSyncExternalStore(subscribe, () => state, () => state);
