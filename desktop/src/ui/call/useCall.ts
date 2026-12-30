// The one call of this computer: microphone, camera, optional screen sharing, and peer connection.

import { useCallback, useEffect, useRef, useState } from 'react';

import type { AppState, Call, CallWhat } from '../../shared/api.ts';
import { act, quietly, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { shownName } from '../web.ts';
import { followMedia } from './mediaNow.ts';
import { CAM, CallPeer, MIC, SCREEN } from './peer.ts';
import type { Slot, Tracks } from './peer.ts';

const MICROPHONE = { audio: { echoCancellation: true, noiseSuppression: true, autoGainControl: true } };
const SCREEN_ASK = { video: { frameRate: 30 }, audio: false };
const CAMERA = { video: { width: { ideal: 1280 }, height: { ideal: 720 }, frameRate: { ideal: 30 } } };

/** What is said when a call is over, or nothing when there is nothing to tell. */
export function endWords(why: string, name: string, incoming: boolean): string {
  if (why === 'connection') return t('desk.callLost');
  if (why === 'locked') return t('desk.callLocked', { name });
  if (why === 'unavailable') return incoming ? '' : t('desk.callNoScreenThere', { name });
  if (incoming) return '';
  if (why === 'timeout') return t('desk.callUnanswered', { name });
  if (why === 'declined') return t('desk.callRefused', { name });
  if (why === 'busy') return t('desk.callBusy', { name });
  if (why === 'noway') return t('desk.callNoway', { name });
  if (why === 'unreachable') return t('desk.callNoWay', { name });
  return ['off', 'hidden', 'unpaired', 'old'].includes(why) ? t('desk.callImpossible', { name }) : '';
}

export interface CallView {
  call: Call | null;
  name: string;
  mic: boolean; cam: boolean; screen: boolean;
  own: MediaStreamTrack | null;
  theirs: { cam: MediaStreamTrack | null; screen: MediaStreamTrack | null };
  toggleMic: () => void; toggleCam: () => void; toggleScreen: () => void;
  ask: (what: CallWhat) => void; answer: (yes: boolean) => void;
  closing: boolean; keep: () => void; endAndClose: () => void;
}

export function useCall(app: AppState): CallView {
  const { go } = useNav();
  const said = app.hub?.services.call;
  const call = said && said.state !== 'idle' && said.mode !== 'screen' ? said : null;
  const state = call?.state ?? 'idle';
  const active = state === 'open' || state === 'ringing_out' ? call!.id : '';
  const open = state === 'open' ? call!.id : '';
  const name = shownName(said?.name ?? '');

  const tracks = useRef<Tracks>([null, null, null]);
  const peer = useRef<CallPeer | null>(null);
  const seen = useRef(0);
  const [on, setOn] = useState({ mic: false, cam: false, screen: false });
  const [size, setSize] = useState({ w: 0, h: 0 });
  const [own, setOwn] = useState<MediaStreamTrack | null>(null);
  const [theirs, setTheirs] = useState<Tracks>([null, null, null]);
  const [closing, setClosing] = useState(false);
  const current = useRef(active);
  current.current = active;

  const set = useCallback((slot: Slot, track: MediaStreamTrack | null) => {
    if (tracks.current[slot] !== track) tracks.current[slot]?.stop();
    tracks.current[slot] = track;
    void peer.current?.set(slot, track);
    if (slot === CAM) setOwn(track);
    setOn((was) => ({ ...was, [slot === MIC ? 'mic' : slot === CAM ? 'cam' : 'screen']: Boolean(track) }));
  }, []);

  const take = useCallback(async (slot: Slot) => {
    const mine = current.current;
    try {
      const media = navigator.mediaDevices;
      let stream: MediaStream;
      if (slot === SCREEN) {
        const [first] = await bridge().call('shareSources', 'screen');
        if (!first) throw new Error('no screen');
        await bridge().call('shareChoose', first.id);
        stream = await media.getDisplayMedia(SCREEN_ASK);
      } else stream = await media.getUserMedia(slot === MIC ? MICROPHONE : CAMERA);
      const track = stream.getTracks()[0] ?? null;
      if (!mine || current.current !== mine) return track?.stop();
      if (slot === SCREEN && track) {
        const { width = 0, height = 0 } = track.getSettings();
        setSize({ w: width, h: height });
        track.onended = () => set(SCREEN, null);
      }
      return set(slot, track), track;
    } catch {
      if (current.current === mine) say(t(slot === MIC ? 'desk.callNoMic' : slot === CAM ? 'desk.callNoCam' : 'desk.callNoScreen'), true);
    }
  }, [set]);

  useEffect(() => {
    if (!active) return undefined;
    void take(MIC);
    return () => { for (const slot of [MIC, CAM, SCREEN] as const) set(slot, null); };
  }, [active, take, set]);

  const incoming = call?.incoming ?? false;
  useEffect(() => {
    if (!open) return undefined;
    let sent: Promise<unknown> = Promise.resolve();
    let connected = false;
    const sound = new Audio();
    const made = new CallPeer((said?.ice ?? []) as RTCIceServer[], {
      send: (signal) => { sent = sent.then(() => act('callSignal', signal)); },
      tracks: (next) => { setTheirs(next); if (next[MIC]) { sound.srcObject = new MediaStream([next[MIC]]); void sound.play().catch(() => {}); } },
      state: (next) => {
        if (next === 'connected') connected = true;
        else { say(connected ? t('desk.callLost') : t('desk.callNoWay', { name }), true); quietly('callEnd'); }
      },
    });
    peer.current = made;
    seen.current = 0;
    for (const slot of [MIC, CAM, SCREEN] as const) void made.set(slot, tracks.current[slot] ?? null);
    if (!incoming) void made.offer();
    return () => { made.close(); peer.current = null; sound.srcObject = null; setTheirs([null, null, null]); };
  }, [open]);

  useEffect(() => (open && call?.device ? followMedia(call.device, () => peer.current) : undefined), [open, call?.device]);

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
    if (active) quietly('callMedia', { ...on, ...(on.screen && size.w && size.h ? size : {}) });
  }, [active, open, on.mic, on.cam, on.screen, size.w, size.h]);

  useEffect(() => { go({ call: Boolean(active) }); }, [active, go]);

  async function allow(what: CallWhat) {
    const track = tracks.current[SCREEN] ?? await take(SCREEN) ?? null;
    let yes = Boolean(track);
    const surface = track?.getSettings().displaySurface;
    if (yes && what === 'control' && surface && surface !== 'monitor') {
      say(t('desk.controlWindow', { name }), true);
      yes = false;
    }
    if (yes && what === 'control') {
      const { width = 0, height = 0 } = track!.getSettings();
      await act('callMedia', { mic: on.mic, cam: on.cam, screen: true, ...(width && height ? { w: width, h: height } : {}) });
    }
    quietly('callSay', what, yes);
  }

  const counts = useRef({ refused: 0, stops: 0 });
  useEffect(() => {
    const [refused, stops] = [call?.refused ?? 0, call?.stops ?? 0];
    if (refused > counts.current.refused) say(t('desk.callNotAllowed', { name }));
    if (stops > counts.current.stops) set(SCREEN, null);
    counts.current = { refused, stops };
  }, [call?.refused, call?.stops]);

  const last = useRef({ state: 'idle', incoming: false });
  useEffect(() => {
    if (state === 'idle' && last.current.state !== 'idle') {
      const words = endWords(said?.why ?? '', name, last.current.incoming);
      if (words) say(words);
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
    call, name, ...on, own,
    theirs: { cam: theirs[CAM] ?? null, screen: theirs[SCREEN] ?? null },
    toggleMic: () => {
      const track = tracks.current[MIC];
      if (!track) return void take(MIC);
      track.enabled = !track.enabled;
      setOn((was) => ({ ...was, mic: track.enabled }));
    },
    toggleCam: () => (tracks.current[CAM] ? set(CAM, null) : void take(CAM)),
    toggleScreen: () => (tracks.current[SCREEN] ? set(SCREEN, null) : void take(SCREEN)),
    ask: (what) => quietly('callAsk', what),
    answer: (yes) => { const what = call?.ask; if (what) { if (yes) void allow(what); else quietly('callSay', what, false); } },
    closing,
    keep: () => setClosing(false),
    endAndClose: () => { leaving.current = true; setClosing(false); void act('callEnd').then(() => window.close()); },
  };
}
