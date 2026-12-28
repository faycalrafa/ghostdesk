import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import { buildCall, mayUseMedia, shareArea } from '../src/main/calls.ts';
import { AskScreen } from '../src/ui/call/AskScreen.tsx';
import { pictureAt } from '../src/ui/call/SharedScreen.tsx';
import type { AppState, Call, ChatMessage } from '../src/shared/api.ts';
import { CallBar, duration } from '../src/ui/call/CallBar.tsx';
import { CallPage } from '../src/ui/call/CallPage.tsx';
import { CAM, CallPeer, MIC, preferred } from '../src/ui/call/peer.ts';
import type { Signal } from '../src/ui/call/peer.ts';
import { Ringing } from '../src/ui/call/Ringing.tsx';
import { endWords } from '../src/ui/call/useCall.ts';
import type { CallView } from '../src/ui/call/useCall.ts';
import { callText } from '../src/ui/chat/Bubble.tsx';
import { chatEntries } from '../src/ui/chat/ChatList.tsx';
import { ThreadPage } from '../src/ui/chat/Thread.tsx';
import { deviceTiles, knownDevices } from '../src/ui/devices/deviceModel.ts';
import { START, moved } from '../src/ui/nav.ts';
import sample from './sample-state.json';

class FakeConnection {
  static last: FakeConnection;
  lines: { direction: string; sender: { track: unknown; replaceTrack: (track: unknown) => Promise<void> }; receiver: { track: string } }[] = [];
  log: string[] = [];
  remoteDescription: unknown = null;
  connectionState = 'new';
  onicecandidate: (event: { candidate: unknown }) => void = () => {};
  onconnectionstatechange = () => {};
  constructor(readonly config: RTCConfiguration) { FakeConnection.last = this; }
  private line(kind: string) {
    const sender = { track: null as unknown, replaceTrack: async (track: unknown) => { sender.track = track; } };
    this.lines.push({ direction: 'recvonly', sender, receiver: { track: kind } });
  }
  addTransceiver(kind: string, { direction }: { direction: string }) {
    this.line(kind);
    this.lines.at(-1)!.direction = direction;
    this.log.push(`add ${kind}`);
  }
  getTransceivers() { return this.lines; }
  async createOffer() { return { type: 'offer', sdp: 'o' }; }
  async createAnswer() { return { type: 'answer', sdp: 'a' }; }
  async setLocalDescription() { this.log.push('local'); }
  async setRemoteDescription(description: { type: string }) {
    this.remoteDescription = description;
    if (description.type === 'offer') for (const kind of ['audio', 'video', 'video']) this.line(kind);
    this.log.push(`remote ${description.type}`);
  }
  async addIceCandidate({ candidate }: { candidate: string }) { this.log.push(`ice ${candidate}`); }
  close() { this.log.push('close'); }
}

function peer() {
  const sent: Signal[] = [];
  const states: string[] = [];
  const made = new CallPeer([], { send: (signal) => sent.push(signal), tracks: () => {}, state: (state) => states.push(state) },
    FakeConnection as unknown as typeof RTCPeerConnection);
  return { made, sent, states, fake: FakeConnection.last };
}

const candidate = (c: string): Signal => ({ ice: { c, mid: '0', line: 0 } });

test('the caller offers sound, camera and screen, and a candidate that came early waits for the answer', async () => {
  const { made, sent, fake } = peer();
  await made.take(candidate('early'));
  await made.offer();
  fake.onicecandidate({ candidate: { candidate: 'mine', sdpMid: '0', sdpMLineIndex: 0 } });
  await made.take({ sdp: { type: 'answer', sdp: 'a' } });
  expect(fake.log).toEqual(['add audio', 'add video', 'add video', 'local', 'remote answer', 'ice early']);
  expect(fake.lines.map((line) => line.direction)).toEqual(['sendrecv', 'sendrecv', 'sendrecv']);
  expect(sent).toEqual([{ sdp: { type: 'offer', sdp: 'o' } }, candidate('mine')]);
  expect(fake.config.bundlePolicy).toBe('max-bundle');
});

test('the asked side answers on the three lines of the offer and sends what it has', async () => {
  const { made, sent, fake } = peer();
  const mic = { kind: 'audio' } as MediaStreamTrack;
  await made.set(MIC, mic);
  await made.take({ sdp: { type: 'offer', sdp: 'o' } });
  await made.take(candidate('late'));
  expect(fake.log).toEqual(['remote offer', 'local', 'ice late']);
  expect(fake.lines.map((line) => [line.direction, line.sender.track])).toEqual([['sendrecv', mic], ['sendrecv', null], ['sendrecv', null]]);
  expect(sent).toEqual([{ sdp: { type: 'answer', sdp: 'a' } }]);
});

test('the camera goes on and off without a new offer, and the end closes the connection', async () => {
  const { made, sent, states, fake } = peer();
  await made.offer();
  const cam = { kind: 'video' } as MediaStreamTrack;
  await made.set(CAM, cam);
  expect(fake.lines[CAM]!.sender.track).toBe(cam);
  await made.set(CAM, null);
  expect(fake.lines[CAM]!.sender.track).toBeNull();
  expect(sent).toHaveLength(1);
  made.close();
  fake.connectionState = 'failed';
  fake.onconnectionstatechange();
  fake.onicecandidate({ candidate: { candidate: 'after' } });
  expect(fake.log.at(-1)).toBe('close');
  expect([sent.length, states]).toEqual([1, []]);
});

test('H.264 constrained baseline comes first, then VP8, and no other picture codec', () => {
  const codec = (mimeType: string, sdpFmtpLine?: string) => ({ mimeType, sdpFmtpLine, clockRate: 90000 });
  const all = [codec('video/VP9'), codec('video/rtx'), codec('video/VP8'), codec('video/H264', 'profile-level-id=640c1f'), codec('video/H264', 'profile-level-id=42e01f')];
  expect(preferred(all).map((c) => c.mimeType + (c.sdpFmtpLine ?? ''))).toEqual(['video/H264profile-level-id=42e01f', 'video/VP8', 'video/rtx']);
});

test('microphone and camera are for the own page while a call is on, and nothing else is', () => {
  for (const origin of ['app://ghostdesk', 'app://ghostdesk/']) {
    expect(mayUseMedia(origin, 'media', 'open')).toBe(true);
    expect(mayUseMedia(origin, 'media', 'ringing_out')).toBe(true);
    expect(mayUseMedia(origin, 'display-capture', 'open')).toBe(true);
    expect(mayUseMedia(origin, 'display-capture', 'idle')).toBe(false);
    for (const state of ['idle', 'ringing_in', undefined]) expect(mayUseMedia(origin, 'media', state)).toBe(false);
    expect(mayUseMedia(origin, 'geolocation', 'open')).toBe(false);
  }
  for (const origin of ['app://ghostdesk.evil', 'https://ghostdesk', '']) expect(mayUseMedia(origin, 'media', 'open')).toBe(false);
});

test('the calls of the window become the actions of the host', () => {
  const id = 'a'.repeat(32);
  expect(buildCall('callStart', [id])).toEqual({ path: '/api/hub/call/start', method: 'POST', body: { contact: id } });
  expect(buildCall('callSignal', [{ ice: { c: 'candidate:1', mid: '0', line: 0, extra: 1 } }]).body).toEqual({ ice: { c: 'candidate:1', mid: '0', line: 0 } });
  expect(buildCall('callSignal', [{ sdp: { type: 'offer', sdp: 'v=0' } }]).body).toEqual({ sdp: { type: 'offer', sdp: 'v=0' } });
  expect(buildCall('callMedia', [{ mic: true, cam: false, screen: true, w: 1920, h: 1080 }]).body).toEqual({ mic: true, cam: false, screen: true, w: 1920, h: 1080 });
  for (const bad of [{ sdp: { type: 'pranswer', sdp: 'x' } }, { sdp: { type: 'offer', sdp: 'x'.repeat(60_001) } }, { ice: { c: 'x'.repeat(1001), mid: '0', line: 0 } }, {}]) {
    expect(() => buildCall('callSignal', [bad])).toThrow('Invalid request.');
  }
});

test('the end of a call is said to who made it', () => {
  expect(endWords('timeout', 'Karim', false)).toBe('Karim did not answer.');
  expect(endWords('declined', 'Karim', false)).toBe('Karim declined.');
  expect(endWords('busy', 'Karim', false)).toBe('Karim is in another call.');
  expect(endWords('unreachable', 'Karim', false)).toBe('No direct way to Karim. A computer in node mode would help.');
  expect(endWords('connection', 'Karim', true)).toBe('The connection was lost.');
  expect(endWords('locked', 'Karim', false)).toBe('Unlock Karim first.');
  expect([endWords('ended', 'Karim', false), endWords('timeout', 'Karim', true)]).toEqual(['', '']);
  expect(endWords('declined', 'Karim', false, true)).toBe('Karim did not allow it.');
  expect(endWords('unpaired', 'Karim', false, true)).toBe("Update the app on Karim's device.");
  expect(endWords('timeout', 'Karim', false, true)).toBe('Karim did not answer.');
});

test('a call is a line of the chat', () => {
  const line = { kind: 'call', out: false, ms: 61_000, why: 'ended' } as ChatMessage;
  expect(callText(line)).toBe('Call · 2 min');
  expect(callText({ ...line, ms: 0 })).toBe('Missed call');
  expect(callText({ ...line, ms: 0, why: 'declined' })).toBe('Declined call');
  expect(callText({ ...line, ms: 0, out: true })).toBe('No answer');
});

const app = sample as unknown as AppState;
const media = { mic: true, cam: false, screen: false, w: 0, h: 0 };
const call: Call = {
  state: 'open', id: '1'.repeat(16), mode: 'call', contact: 'a'.repeat(32), name: 'Karim', device: 'a'.repeat(32), incoming: false,
  since: Date.now() - 192_000, media, theirs: media, ask: '', asked: '', given: false, got: false, refused: 0, stops: 0, why: '', ice: [], seq: 0, signals: [],
};
const view: CallView = {
  call, name: 'Karim', mic: true, cam: false, screen: false, own: null, theirs: { cam: null, screen: null },
  toggleMic: () => {}, toggleCam: () => {}, toggleScreen: () => {}, ask: () => {}, answer: () => {}, closing: false, keep: () => {}, endAndClose: () => {},
};

test('the page of a call, its bar and the ringing', () => {
  expect([duration(192_000), duration(3_600_000)]).toEqual(['03:12', '1:00:00']);
  const page = renderToStaticMarkup(<CallPage app={app} view={view} />);
  for (const word of ['Karim', '03:12', 'Turn the microphone off', 'Turn the camera on', 'Share your screen', 'End call', 'class="avatar"']) expect(page, word).toContain(word);
  expect(renderToStaticMarkup(<CallPage app={app} view={{ ...view, call: { ...call, state: 'ringing_out' } }} />)).toContain('Ringing…');
  const bar = renderToStaticMarkup(<CallBar call={call} />);
  for (const word of ['In a call with Karim · 03:12', 'Back to the call']) expect(bar).toContain(word);
  const ringing = renderToStaticMarkup(<Ringing name="Karim" />);
  for (const word of ['Karim is calling', 'Decline', 'Answer']) expect(ringing).toContain(word);
});

test('a chat has one button to call, disabled with its reason when the person is away', () => {
  const entry = chatEntries(app.hub!.services.chat!.threads, knownDevices(app.hub, app.nearby)).open[0]!;
  const page = (online: boolean) => renderToStaticMarkup(<ThreadPage app={app} entry={{ ...entry, thread: { ...entry.thread!, online }, device: online ? entry.device : undefined }} />);
  expect(page(true)).toMatch(/aria-label="Call Karim[^"]*"/);
  expect(page(true)).not.toContain('Talk live');
  expect(page(false)).toContain('cannot be reached now.');
});

test('the page of the call is a place, and any other move leaves it', () => {
  const there = moved(START, { call: true });
  expect([there.call, there.opened]).toEqual([true, true]);
  expect(moved(there, { tab: 'devices' }).call).toBe(false);
  expect(moved(there, { chat: 'x' }).call).toBe(false);
});

test('a place on the shared picture: the letter boxes give none', () => {
  const landscape = { width: 1920, height: 1080 };
  const box = { width: 800, height: 800 }; // bars of 175 above and below
  expect(pictureAt(box, landscape, 0, 175)).toEqual({ x: 0, y: 0 });
  expect(pictureAt(box, landscape, 400, 400)).toEqual({ x: 32768, y: 32768 });
  expect(pictureAt(box, landscape, 800, 625)).toEqual({ x: 65535, y: 65535 });
  expect([pictureAt(box, landscape, 400, 170), pictureAt(box, landscape, 400, 630)]).toEqual([null, null]);
  const portrait = { width: 720, height: 1600 }; // bars of 220 left and right
  expect(pictureAt(box, portrait, 220, 0)).toEqual({ x: 0, y: 0 });
  expect(pictureAt(box, portrait, 580, 800)).toEqual({ x: 65535, y: 65535 });
  expect([pictureAt(box, portrait, 100, 400), pictureAt(box, portrait, 700, 400), pictureAt(box, { width: 0, height: 0 }, 1, 1)]).toEqual([null, null, null]);
});

test('questions about the screen and a look at an own device', () => {
  const id = 'a'.repeat(32);
  expect(buildCall('callStart', [id, 'screen']).body).toEqual({ contact: id, mode: 'screen' });
  expect(buildCall('callAsk', ['control'])).toEqual({ path: '/api/hub/call/ask', method: 'POST', body: { what: 'control' } });
  expect(buildCall('callSay', ['screen', false]).body).toEqual({ what: 'screen', yes: false });
  expect(buildCall('callStop', ['control']).body).toEqual({ what: 'control' });
  expect(() => buildCall('callAsk', ['all'])).toThrow('Invalid request.');
  const area = { x: 1920, y: 0, w: 2560, h: 1440, tw: 4480, th: 1440 };
  expect(buildCall('callMedia', [{ mic: false, cam: false, screen: true, w: 2560, h: 1440, area }]).body!.area).toEqual(area);
  const display = (x: number, width: number, height: number) => ({ bounds: { x, y: 0, width, height }, scaleFactor: 1 });
  expect(shareArea(2560, 1440, [display(0, 1920, 1080), display(1920, 2560, 1440)])).toEqual(area);
  expect([shareArea(1920, 1080, [display(0, 1920, 1080)]), shareArea(1920, 1080, [display(0, 1920, 1080), display(1920, 1920, 1080)])]).toEqual([undefined, undefined]);
  expect(renderToStaticMarkup(<AskScreen name="Karim" what="control" onAnswer={() => {}} />)).toContain('Karim wants to see and control your screen.');
  const device = { id, type: 'phone', relation: 'own', online: true, removed: false } as Parameters<typeof deviceTiles>[0];
  const services = app.hub!.services.call ? app.hub!.services : { ...app.hub!.services, call };
  const labels = (change: object) => deviceTiles({ ...device, ...change }, services).map((tile) => tile.label);
  expect(labels({})).toContain('Control');
  expect(labels({ type: 'desktop' })).toContain('See live');
  expect(labels({ relation: 'friend' })).toContain('Control');
  expect(labels({ relation: 'friend', type: 'desktop' })).not.toContain('See live');
  expect(labels({ relation: 'stranger' })).not.toContain('Control');
  const asking = { ...call, mode: 'screen' as const, state: 'ringing_out' as const };
  expect(renderToStaticMarkup(<CallBar call={asking} />)).toContain('Asking Karim for control');
});

test('the page of a shared screen: the menu, control, and no microphone for a look', () => {
  const theirs = { ...media, screen: true };
  const track = {} as MediaStreamTrack;
  const controlled = renderToStaticMarkup(<CallPage app={app} view={{ ...view, call: { ...call, theirs, got: true }, theirs: { cam: null, screen: track } }} />);
  for (const word of ['More', 'You control Karim', 'sharedScreen controlled']) expect(controlled, word).toContain(word);
  const given = renderToStaticMarkup(<CallPage app={app} view={{ ...view, call: { ...call, given: true } }} />);
  for (const word of ['Karim controls this screen', 'Stop']) expect(given).toContain(word);
  const look = renderToStaticMarkup(<CallPage app={app} view={{ ...view, call: { ...call, mode: 'screen' } }} />);
  expect(look).not.toContain('microphone');
  expect(look).toContain('End call');
});
