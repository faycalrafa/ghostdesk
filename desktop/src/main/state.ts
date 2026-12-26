// Follows what GhostDesk says about itself and hands it on. No Electron here, so that it can be tested.

import type { Access, AppState, HubState, NearbyState, StatusState, SystemState, TailscalePeer } from '../shared/api.ts';
import { hubState, nearbyState, peersState, statusState } from './calls.ts';
import type { HostCall } from './calls.ts';
import { HostError } from './host.ts';

const BACKOFF_MS = [1000, 2000, 4000, 8000];
const STATUS_MS = 5000;
const NEARBY_MS = 2000;
const PEERS_MS = 15_000;
const BUSY_MS = 700; // while something moves or waits for an answer

type WithAddress = Access & { url?: string };

export interface FollowOptions {
  get: (call: HostCall, signal: AbortSignal) => Promise<unknown>;
  emit: (state: AppState) => void;
  system: () => Promise<SystemState>;
  /** A request of this app to control a computer was allowed: its address, which is used once. */
  granted?: (url: string, action: 'open' | 'copy') => void;
  sleep?: (ms: number, signal: AbortSignal) => Promise<void>;
}

export interface Follower {
  readonly state: AppState;
  /** Status and devices are asked for only while the window can be seen. */
  visible(on: boolean): void;
  /** Asks again now, after something was changed. */
  refresh(): void;
  /** The address goes to `granted` when the request `access` is allowed. */
  expect(access: string, action?: 'open' | 'copy'): void;
  stop(): void;
}

function pause(ms: number, signal: AbortSignal): Promise<void> {
  return new Promise((done) => {
    const end = () => {
      clearTimeout(timer);
      signal.removeEventListener('abort', end);
      done();
    };
    const timer = setTimeout(end, ms);
    signal.addEventListener('abort', end);
  });
}

export function followState({ get, emit, system, granted = () => {}, sleep = pause }: FollowOptions): Follower {
  const state: AppState = { connection: 'starting', hub: null, nearby: null, status: null, system: null, peers: [] };
  const life = new AbortController();
  const expected = new Map<string, 'open' | 'copy'>();
  let seen = true;
  let wake = new AbortController();
  let last = '';

  function change(next: Partial<AppState>) {
    Object.assign(state, next);
    if (life.signal.aborted) return;
    const text = JSON.stringify(state);
    if (text === last) return;
    last = text;
    emit(structuredClone(state));
  }

  function nudge() {
    wake.abort();
    wake = new AbortController();
  }

  async function followHub() {
    let since = 0;
    let failures = 0;
    while (!life.signal.aborted) {
      try {
        const hub = await get(hubState(since), life.signal) as HubState;
        since = hub.version;
        const back = state.connection !== 'up';
        failures = 0;
        change({ hub, connection: 'up' });
        if (back) nudge();
      } catch (error) {
        const status = error instanceof HostError ? error.status : 0;
        since = 0; // a restarted GhostDesk counts from the start again
        change({ connection: status === 403 ? 'refused' : 'down' });
        await sleep(BACKOFF_MS[Math.min(failures++, BACKOFF_MS.length - 1)]!, life.signal);
      }
    }
  }

  // The address carries the permission: it is used here, once, and never handed on.
  function withoutAddresses(nearby: NearbyState): NearbyState {
    const access = nearby.access.map(({ url, ...rest }: WithAddress) => {
      if (rest.state !== 'waiting') {
        const action = expected.get(rest.id);
        expected.delete(rest.id);
        if (action && rest.state === 'granted' && url) granted(url, action);
      }
      return rest;
    });
    return { ...nearby, access };
  }

  const busy = () => expected.size > 0 || Boolean(state.nearby?.transfers.some((t) => t.state === 'waiting' || t.state === 'active'));

  async function every(ms: () => number, ask: () => Promise<void>) {
    while (!life.signal.aborted) {
      if ((seen || expected.size) && state.connection === 'up') await ask().catch(() => {});
      await sleep(ms(), AbortSignal.any([life.signal, wake.signal]));
    }
  }

  void followHub();
  void every(() => STATUS_MS, async () => {
    const [status, own] = await Promise.all([get(statusState(), life.signal), system()]);
    change({ status: status as StatusState, system: own });
  });
  void every(() => (busy() ? BUSY_MS : NEARBY_MS), async () => {
    change({ nearby: withoutAddresses(await get(nearbyState(seen), life.signal) as NearbyState) });
  });
  void every(() => PEERS_MS, async () => {
    if (!seen) return;
    const peers = await get(peersState(), life.signal);
    if (Array.isArray(peers)) change({ peers: peers as TailscalePeer[] });
  });
  void system().then((own) => change({ system: own }), () => {});

  return {
    state,
    visible(on) {
      if (on && !seen) nudge();
      seen = on;
    },
    refresh: nudge,
    expect(access, action = 'open') {
      expected.set(access, action);
      nudge();
    },
    stop: () => life.abort(),
  };
}
