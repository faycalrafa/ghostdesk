// The one live screen session of this computer: peer, signals, chooser, control, and cleaning.
// No microphone, no camera, and no audio element; CallPeer stays unchanged with its three lines.

import { useCallback, useEffect, useRef, useState } from 'react';

import type { AppState, CallWhat, Live, ShareKind, ShareSource } from '../../shared/api.ts';
import { act, quietly, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { followMedia } from '../call/mediaNow.ts';
import { CallPeer, SCREEN, liveStats } from '../call/peer.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { shownName } from '../web.ts';

const SLOW_FPS = 5;
const SCREEN_ASK = { video: { frameRate: 30 }, audio: false };

/** What is said when a live screen session ends, or nothing when there is nothing to tell. */
export function liveEndWords(why: string, name: string, incoming: boolean): string {
  if (why === 'connection') return t('desk.callLost');
  if (why === 'locked') return t('desk.callLocked', { name });
  if (why === 'unavailable') return incoming ? '' : t('desk.callNoScreenThere', { name });
  if (incoming) return '';
  if (why === 'declined') return t('desk.controlRefused', { name });
  if (why === 'unpaired') return t('desk.updateApp', { name });
  if (why === 'timeout') return t('desk.callUnanswered', { name });
  if (why === 'busy') return t('desk.callBusy', { name });
  if (why === 'noway') return t('desk.callNoway', { name });
  if (why === 'unreachable') return t('desk.callNoWay', { name });
  return ['off', 'hidden', 'old'].includes(why) ? t('desk.callImpossible', { name }) : '';
}

/** Wayland returns one source from the portal (choose immediately); X11 returns many (show list). */
export async function chooseSource(
  sources: ShareSource[],
  onOne: (id: string) => Promise<void>,
  onMany: (list: ShareSource[]) => void,
): Promise<'none' | 'chosen' | 'many'> {
  if (sources.length === 0) return 'none';
  if (sources.length === 1) {
    await onOne(sources[0]!.id);
    return 'chosen';
  }
  onMany(sources);
  return 'many';
}

export interface LiveView {
  live: Live | null;
  name: string;
  screen: boolean;
  stats: { fps: number; ms: number } | null;
  /** Under 5 pictures a second for 3 s. */
  slow: boolean;
  asking: boolean;
  sources: ShareSource[] | null;
  theirs: { screen: MediaStreamTrack | null };
  accept: (kind: ShareKind) => Promise<void>;
  pick: (id: string) => Promise<void>;
  decline: () => void;
  askControl: (on: boolean) => void;
  end: () => void;
  closing: boolean;
  keep: () => void;
  endAndClose: () => void;
}

export function useLive(app: AppState): LiveView {
  const { go } = useNav();
  const said = app.hub?.services.live;
  const live = said && said.state !== 'idle' ? said : null;
  const state = live?.state ?? 'idle';
  const active = state === 'open' || state === 'ringing_out' ? live!.id : '';
  const open = state === 'open' ? live!.id : '';
  const incoming = live?.incoming ?? false;
  const ownDevice = app.hub?.devices?.some((d) => d.id === live?.device && d.relation === 'own') ?? false;
  const name = shownName(said?.name ?? '');

  const screenTrack = useRef<MediaStreamTrack | null>(null);
  const peer = useRef<CallPeer | null>(null);
  const seen = useRef(0);
  const shareWhat = useRef<ShareKind>('screen');
  const [screen, setScreenOn] = useState(false);
  const [size, setSize] = useState({ w: 0, h: 0 });
  const [theirs, setTheirs] = useState<MediaStreamTrack | null>(null);
  const [stats, setStats] = useState<{ fps: number; ms: number } | null>(null);
  const [slow, setSlow] = useState(false);
  const [sources, setSources] = useState<ShareSource[] | null>(null);
  const [choosing, setChoosing] = useState<ShareKind>('screen');
  const [closing, setClosing] = useState(false);
  const current = useRef(active);
  current.current = active;
  const currentId = useRef(live?.id ?? '');
  currentId.current = live?.id ?? '';

  const setScreen = useCallback((track: MediaStreamTrack | null) => {
    if (screenTrack.current !== track) screenTrack.current?.stop();
    screenTrack.current = track;
    void peer.current?.set(SCREEN, track);
    setScreenOn(Boolean(track));
  }, []);

  const capture = useCallback(async (kind: ShareKind, sourceId: string): Promise<MediaStreamTrack | null> => {
    const mine = currentId.current;
    try {
      await bridge().call('shareChoose', sourceId);
      const stream = await navigator.mediaDevices.getDisplayMedia(SCREEN_ASK);
      const track = stream.getTracks()[0] ?? null;
      if (!mine || currentId.current !== mine) { track?.stop(); return null; }
      if (track) {
        const { width = 0, height = 0 } = track.getSettings();
        shareWhat.current = kind;
        setSize({ w: width, h: height });
        track.onended = () => { setScreen(null); say(t('desk.liveEnded')); };
      }
      setScreen(track);
      return track;
    } catch {
      if (currentId.current === mine) say(t('desk.callNoScreen'), true);
      return null;
    }
  }, [setScreen]);

  const finishPick = useCallback(async (kind: ShareKind, sourceId: string) => {
    const track = await capture(kind, sourceId);
    setSources(null);
    if (!track) return quietly('liveDecline');
    const { width = 0, height = 0 } = track.getSettings();
    await act('liveMedia', { mic: false, cam: false, screen: true, ...(width && height ? { w: width, h: height } : {}), what: kind });
    await act('liveTake');
  }, [capture]);

  const accept = useCallback(async (kind: ShareKind) => {
    setChoosing(kind);
    try {
      const list = await bridge().call('shareSources', kind);
      if (await chooseSource(list, (id) => finishPick(kind, id), setSources) === 'none') {
        say(t('desk.callNoScreen'), true);
        quietly('liveDecline');
      }
    } catch { say(t('desk.callNoScreen'), true); quietly('liveDecline'); }
  }, [finishPick]);

  const decline = useCallback(() => { setSources(null); setScreen(null); quietly('liveDecline'); }, [setScreen]);
  useEffect(() => (active ? () => setScreen(null) : undefined), [active, setScreen]);

  useEffect(() => {
    if (!open) return undefined;
    let sent: Promise<unknown> = Promise.resolve();
    let connected = false;
    const made = new CallPeer((said?.ice ?? []) as RTCIceServer[], {
      send: (signal) => { sent = sent.then(() => act('liveSignal', signal)); },
      tracks: (next) => { made.lowLatency(SCREEN); setTheirs(next[SCREEN] ?? null); },
      state: (next) => {
        if (next === 'connected') connected = true;
        else {
          say(connected ? t('desk.callLost') : t('desk.callNoWay', { name }), true);
          quietly('liveEnd');
        }
      },
    });
    peer.current = made;
    seen.current = 0;
    void made.set(SCREEN, screenTrack.current);
    if (incoming) void made.offer();
    return () => {
      made.close();
      peer.current = null;
      setTheirs(null);
    };
  }, [open]);

  useEffect(() => {
    if (!open || !theirs) { setStats(null); setSlow(false); return undefined; }
    let few = 0;
    let prev: { delay: number; emitted: number } | undefined;
    const timer = setInterval(() => {
      void peer.current?.stats().then((report) => {
        if (!report) return;
        const sample = liveStats(report.values() as Iterable<Record<string, unknown>>, prev);
        if (!sample) return;
        prev = { delay: sample.delay, emitted: sample.emitted };
        setStats({ fps: sample.fps, ms: sample.ms });
        few = sample.fps < SLOW_FPS ? few + 1 : 0;
        setSlow(few >= 3);
      });
    }, 1000);
    return () => { clearInterval(timer); setStats(null); };
  }, [open, theirs]);

  useEffect(() => (open && live?.device ? followMedia(live.device, () => peer.current) : undefined), [open, live?.device]);

  useEffect(() => {
    if (!open || !peer.current) return;
    for (const signal of said?.signals ?? []) {
      if (signal.n <= seen.current) continue;
      seen.current = signal.n;
      if (signal.sdp) void peer.current.take({ sdp: signal.sdp });
      else if (signal.ice) void peer.current.take({ ice: signal.ice });
    }
  }, [open, said?.seq]);

  useEffect(() => {
    if (active) quietly('liveMedia', { mic: false, cam: false, screen, what: shareWhat.current, ...(screen && size.w && size.h ? size : {}) });
  }, [active, open, screen, size.w, size.h]);

  useEffect(() => {
    if (!incoming) go({ live: Boolean(active) });
  }, [active, incoming, go]);

  async function allow(what: CallWhat) {
    let track = screenTrack.current;
    if (!track) {
      const list = await bridge().call('shareSources', 'screen').catch(() => []);
      if (list[0]) track = await capture('screen', list[0].id);
    }
    let yes = Boolean(track);
    const surface = track?.getSettings().displaySurface;
    if (yes && what === 'control' && ((surface && surface !== 'monitor') || shareWhat.current === 'window')) {
      say(t('desk.controlWindow', { name }), true);
      yes = false;
    }
    if (yes && what === 'control' && track) {
      const { width = 0, height = 0 } = track.getSettings();
      await act('liveMedia', { mic: false, cam: false, screen: true, what: shareWhat.current, ...(width && height ? { w: width, h: height } : {}) });
    }
    quietly('liveSay', what, yes);
  }

  // Own device: accept without dialog and share the first screen source.
  const takenFor = useRef('');
  useEffect(() => {
    if (ownDevice && state === 'ringing_in' && live && takenFor.current !== live.id) {
      takenFor.current = live.id;
      quietly('liveTake');
    }
  }, [ownDevice, state, live?.id]);
  useEffect(() => {
    if (!ownDevice || !open || !incoming || screenTrack.current) return;
    void bridge().call('shareSources', 'screen').then(async (list) => {
      if (!list[0] || !(await capture('screen', list[0].id))) quietly('liveEnd');
    }, () => quietly('liveEnd'));
  }, [ownDevice, open, incoming, capture]);

  // Incoming question for control during an active live session.
  useEffect(() => {
    if (!incoming || !live?.ask) return;
    if (live.ask === 'control' && shareWhat.current === 'window') quietly('liveSay', 'control', false);
    else if (ownDevice || (live.want === 'control' && live.ask === 'control')) void allow(live.ask);
  }, [incoming, live?.ask, ownDevice, live?.want]);

  // Outgoing "control" to a phone: ask for control once its screen arrives.
  const askedFor = useRef('');
  const phone = app.hub?.devices?.some((device) => device.id === live?.device && device.type === 'phone') ?? false;
  useEffect(() => {
    if (incoming || live?.want !== 'control' || !phone || !live?.theirs.screen || live.got || askedFor.current === open) return;
    askedFor.current = open;
    quietly('liveAsk', 'control');
  }, [incoming, live?.want, phone, open, live?.theirs.screen, live?.got]);

  const counts = useRef({ refused: 0, stops: 0 });
  useEffect(() => {
    const [refused, stops] = [live?.refused ?? 0, live?.stops ?? 0];
    if (refused > counts.current.refused) say(t('desk.callNotAllowed', { name }));
    if (stops > counts.current.stops) {
      setScreen(null);
      say(t('desk.liveEnded'));
    }
    counts.current = { refused, stops };
  }, [live?.refused, live?.stops, name, setScreen]);

  const last = useRef({ state: 'idle', incoming: false });
  useEffect(() => {
    if (state === 'idle' && last.current.state !== 'idle') {
      const words = liveEndWords(said?.why ?? '', name, last.current.incoming);
      if (words) say(words);
      setSources(null);
      setClosing(false);
    }
    last.current = { state, incoming };
  }, [state]);

  const leaving = useRef(false);
  useEffect(() => {
    if (!active) return undefined;
    const ask = (event: BeforeUnloadEvent) => { if (!leaving.current) { event.preventDefault(); setClosing(true); } };
    window.addEventListener('beforeunload', ask);
    return () => window.removeEventListener('beforeunload', ask);
  }, [active]);

  return {
    live, name, screen, stats, slow, asking: (state === 'ringing_in' && !ownDevice) || sources !== null, sources,
    theirs: { screen: theirs }, accept, pick: (id) => finishPick(choosing, id), decline,
    askControl: (on) => quietly(on ? 'liveAsk' : 'liveStop', 'control'), end: () => quietly('liveEnd'),
    closing, keep: () => setClosing(false),
    endAndClose: () => { leaving.current = true; setClosing(false); void act('liveEnd').then(() => window.close()); },
  };
}
