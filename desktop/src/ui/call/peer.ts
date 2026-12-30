// The WebRTC side of one call (contract R9): three media lines, always in the order sound, camera,
// screen, so that nothing is negotiated again when one of them starts or stops.

export type Signal =
  | { sdp: { type: 'offer' | 'answer'; sdp: string } }
  | { ice: { c: string; mid: string; line: number } };

export const MIC = 0;
export const CAM = 1;
export const SCREEN = 2;
export type Slot = typeof MIC | typeof CAM | typeof SCREEN;
export type Tracks = (MediaStreamTrack | null)[];

export interface PeerEvents {
  /** To be handed to the other side, in this order. */
  send: (signal: Signal) => void;
  /** The tracks of the other side, by slot. */
  tracks: (tracks: Tracks) => void;
  state: (state: 'connected' | 'failed') => void;
}

export interface Codec { mimeType: string; sdpFmtpLine?: string | undefined; clockRate: number }

/** H.264 constrained baseline first, then VP8, then what only repairs; nothing else. */
export function preferred<T extends Codec>(codecs: readonly T[]): T[] {
  const rank = (codec: T) => {
    const mime = codec.mimeType.toLowerCase();
    if (mime === 'video/h264') return /profile-level-id=42e0/i.test(codec.sdpFmtpLine ?? '') ? 0 : -1;
    if (mime === 'video/vp8') return 1;
    return /\/(rtx|red|ulpfec|flexfec-03)$/.test(mime) ? 2 : -1;
  };
  return codecs.filter((codec) => rank(codec) >= 0).sort((a, b) => rank(a) - rank(b));
}

export interface VideoCap { maxBitrate: number; maxFramerate?: number; scaleResolutionDownBy?: number }

/** Video sender cap for links over a relay (3 Mbit/s) or port 443 tunnel (1.5 Mbit/s, 15 fps, 854 px wide). */
export function relayVideoCap(way: string, width = 0): VideoCap | null {
  if (way === 'relay443') {
    return { maxBitrate: 1_500_000, maxFramerate: 15, ...(width > 854 ? { scaleResolutionDownBy: width / 854 } : {}) };
  }
  if (way === 'relay') return { maxBitrate: 3_000_000 };
  return null;
}

/** Applies relay bitrate, framerate, and width caps to an RTP video sender. */
export async function applyVideoCap(sender: RTCRtpSender | undefined, way: string, width = 0): Promise<void> {
  const cap = relayVideoCap(way, width);
  if (!sender || !cap) return;
  const params = sender.getParameters();
  const encoding = params.encodings?.[0];
  if (!encoding) return;
  encoding.maxBitrate = cap.maxBitrate;
  if (cap.maxFramerate !== undefined) encoding.maxFramerate = cap.maxFramerate;
  encoding.scaleResolutionDownBy = cap.scaleResolutionDownBy ?? 1;
  await sender.setParameters(params).catch(() => {});
}

export interface LowLatencyReceiver { jitterBufferTarget?: number | null; playoutDelayHint?: number }

/** Sets the lowest playout delay supported by the viewer's receiver. */
export function applyLowLatency(receiver: LowLatencyReceiver | undefined): void {
  if (!receiver) return;
  if ('jitterBufferTarget' in receiver) receiver.jitterBufferTarget = 0;
  else receiver.playoutDelayHint = 0;
}

export interface StatsSample { fps: number; ms: number; delay: number; emitted: number }

/** Reads framesPerSecond and jitter/RTT delay (ms) from a viewer getStats() report. */
export function liveStats(report: Iterable<Record<string, unknown>>, prev?: { delay: number; emitted: number }): StatsSample | null {
  let fps = 0;
  let delay = 0;
  let emitted = 0;
  let rtt = 0;
  let found = false;
  for (const stat of report) {
    if (stat.type === 'inbound-rtp' && stat.kind === 'video') {
      found = true;
      if (typeof stat.framesPerSecond === 'number') fps = Math.round(stat.framesPerSecond);
      if (typeof stat.jitterBufferDelay === 'number') delay = stat.jitterBufferDelay;
      if (typeof stat.jitterBufferEmittedCount === 'number') emitted = stat.jitterBufferEmittedCount;
    } else if (stat.type === 'candidate-pair' && stat.state === 'succeeded' && typeof stat.currentRoundTripTime === 'number') {
      rtt = stat.currentRoundTripTime;
    }
  }
  if (!found) return null;
  const dCount = prev ? emitted - prev.emitted : emitted;
  const dDelay = prev ? delay - prev.delay : delay;
  const ms = dCount > 0 ? Math.round((dDelay / dCount) * 1000) : Math.round(rtt * 1000);
  return { fps, ms, delay, emitted };
}

export class CallPeer {
  private pc: RTCPeerConnection;
  private local: Tracks = [null, null, null];
  private early: RTCIceCandidateInit[] = [];
  private queue: Promise<void> = Promise.resolve();
  private closed = false;

  constructor(iceServers: RTCIceServer[], private events: PeerEvents, Connection: typeof RTCPeerConnection = RTCPeerConnection) {
    this.pc = new Connection({ iceServers, bundlePolicy: 'max-bundle' });
    this.pc.onicecandidate = ({ candidate }) => {
      if (this.closed || !candidate?.candidate) return;
      this.events.send({ ice: { c: candidate.candidate, mid: candidate.sdpMid ?? '', line: candidate.sdpMLineIndex ?? 0 } });
    };
    this.pc.onconnectionstatechange = () => {
      const state = this.pc.connectionState;
      if (!this.closed && (state === 'connected' || state === 'failed')) this.events.state(state);
    };
  }

  /** The caller, once the call is taken. */
  offer(): Promise<void> {
    return this.next(async () => {
      for (const kind of ['audio', 'video', 'video']) this.pc.addTransceiver(kind, { direction: 'sendrecv' });
      await this.prepare();
      await this.describe(await this.pc.createOffer(), 'offer');
    });
  }

  take(signal: Signal): Promise<void> {
    return this.next(async () => {
      if ('ice' in signal) {
        const candidate = { candidate: signal.ice.c, sdpMid: signal.ice.mid, sdpMLineIndex: signal.ice.line };
        if (this.pc.remoteDescription) await this.pc.addIceCandidate(candidate).catch(() => {});
        else this.early.push(candidate);
        return;
      }
      await this.pc.setRemoteDescription(signal.sdp);
      if (signal.sdp.type === 'offer') {
        for (const line of this.pc.getTransceivers()) line.direction = 'sendrecv';
        await this.prepare();
        await this.describe(await this.pc.createAnswer(), 'answer');
      }
      for (const candidate of this.early.splice(0)) await this.pc.addIceCandidate(candidate).catch(() => {});
      this.events.tracks(this.pc.getTransceivers().map((line) => line.receiver.track));
    });
  }

  /** What is sent in a slot from now on; null sends nothing. */
  async set(slot: Slot, track: MediaStreamTrack | null): Promise<void> {
    this.local[slot] = track;
    if (!this.closed) await this.pc.getTransceivers()[slot]?.sender.replaceTrack(track).catch(() => {});
  }

  /** Applies relay video caps on [slot] when the link runs over a relay or port 443 tunnel. */
  async tune(slot: Slot, way: string, width = 0): Promise<void> {
    if (!this.closed) await applyVideoCap(this.pc.getTransceivers()[slot]?.sender, way, width);
  }

  /** Requests minimal receiver jitter buffer delay on [slot]. */
  lowLatency(slot: Slot) {
    if (!this.closed) applyLowLatency(this.pc.getTransceivers()[slot]?.receiver as LowLatencyReceiver | undefined);
  }

  stats(): Promise<RTCStatsReport | null> {
    return this.closed ? Promise.resolve(null) : this.pc.getStats().catch(() => null);
  }

  close() {
    this.closed = true;
    this.pc.close();
  }

  private async describe(description: RTCSessionDescriptionInit, type: 'offer' | 'answer') {
    await this.pc.setLocalDescription(description);
    if (!this.closed) this.events.send({ sdp: { type, sdp: description.sdp ?? '' } });
  }

  private async prepare() {
    const codecs = preferred(globalThis.RTCRtpReceiver?.getCapabilities('video')?.codecs ?? []);
    const lines = this.pc.getTransceivers();
    for (const slot of [CAM, SCREEN]) {
      if (codecs.length) lines[slot]?.setCodecPreferences?.(codecs);
    }
    await Promise.all(lines.map((line, slot) => line.sender.replaceTrack(this.local[slot] ?? null)));
  }

  private next(work: () => Promise<void>): Promise<void> {
    this.queue = this.queue.then(async () => {
      if (!this.closed) await work();
    }).catch(() => {
      if (!this.closed) this.events.state('failed');
    });
    return this.queue;
  }
}
