import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import { buildCall } from '../src/main/calls.ts';
import { ShareChoice } from '../src/main/share.ts';
import type { CapturerSource } from '../src/main/share.ts';
import type { AppState, Call, Live } from '../src/shared/api.ts';
import { CallBar } from '../src/ui/call/CallBar.tsx';
import { applyLowLatency, liveStats } from '../src/ui/call/peer.ts';
import { AskLive } from '../src/ui/live/AskLive.tsx';
import { LiveBar } from '../src/ui/live/LiveBar.tsx';
import { LivePage } from '../src/ui/live/LivePage.tsx';
import { chooseSource, liveEndWords } from '../src/ui/live/useLive.ts';
import type { LiveView } from '../src/ui/live/useLive.ts';
import { START, moved } from '../src/ui/nav.ts';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const id = 'a'.repeat(32);
const media = { mic: false, cam: false, screen: false, w: 0, h: 0 };
const live: Live = {
  state: 'open', id: '2'.repeat(16), mode: 'screen', want: 'view', contact: id, name: 'Karim', device: 'd4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4',
  incoming: false, since: Date.now() - 10_000, media, theirs: { ...media, screen: true, what: 'screen' },
  ask: '', asked: '', given: false, got: false, refused: 0, stops: 0, why: '', ice: [], seq: 0, signals: [],
};
const call: Call = {
  ...live, id: '1'.repeat(16), mode: 'call', media: { ...media, mic: true }, theirs: { ...media, mic: true },
};
const baseView: LiveView = {
  live, name: 'Karim', screen: false, stats: null, slow: false, asking: false, sources: null, theirs: { screen: null },
  accept: async () => {}, pick: async () => {}, decline: () => {}, askControl: () => {}, end: () => {},
  closing: false, keep: () => {}, endAndClose: () => {},
};

const fakeSource = (sid: string, name: string): CapturerSource => ({
  id: sid, name, thumbnail: { toDataURL: () => `data:image/png;base64,${sid}` },
});

test('buildCall maps every live action and rejects invalid values', () => {
  expect(buildCall('liveStart', [id, 'view'])).toEqual({ path: '/api/hub/live/start', method: 'POST', body: { contact: id, want: 'view' } });
  expect(buildCall('liveStart', [id, 'control']).body).toEqual({ contact: id, want: 'control' });
  expect(buildCall('liveStart', [id]).body).toEqual({ contact: id });
  expect(buildCall('liveAsk', ['control'])).toEqual({ path: '/api/hub/live/ask', method: 'POST', body: { what: 'control' } });
  expect(buildCall('liveSay', ['control', true]).body).toEqual({ what: 'control', yes: true });
  expect(buildCall('liveStop', ['control']).body).toEqual({ what: 'control' });
  expect(buildCall('liveTake', [])).toEqual({ path: '/api/hub/live/take', method: 'POST', body: {} });
  expect(buildCall('liveDecline', [])).toEqual({ path: '/api/hub/live/decline', method: 'POST', body: {} });
  expect(buildCall('liveEnd', [])).toEqual({ path: '/api/hub/live/end', method: 'POST', body: {} });
  expect(buildCall('liveSignal', [{ ice: { c: 'candidate:1', mid: '0', line: 0 } }]).body).toEqual({ ice: { c: 'candidate:1', mid: '0', line: 0 } });
  expect(buildCall('liveMedia', [{ mic: false, cam: false, screen: true, w: 1280, h: 720, what: 'window' }]).body).toEqual({
    mic: false, cam: false, screen: true, w: 1280, h: 720, what: 'window',
  });
  expect(() => buildCall('liveStart', [id, 'all'])).toThrow('Invalid request.');
  expect(() => buildCall('liveMedia', [{ mic: false, cam: false, screen: true, what: 'tab' }])).toThrow('Invalid request.');
});

test('ShareChoice filters own window, handles Wayland 1-source and X11 3-source, and uses choose once with expiry', async () => {
  let clock = 1000;
  const wayland = new ShareChoice({
    getSources: async () => [fakeSource('own:1', 'Lightsout'), fakeSource('win:1', 'Terminal')],
    ownId: () => 'own:1',
    now: () => clock,
  });
  const wList = await wayland.sources('window');
  expect(wList).toEqual([{ id: 'win:1', name: 'Terminal', picture: 'data:image/png;base64,win:1' }]);
  expect(wayland.choose('own:1')).toBe(false);
  expect(wayland.choose('win:1')).toBe(true);
  expect(wayland.take()?.id).toBe('win:1');
  expect(wayland.take()).toBeNull(); // consumed once

  // Expired choice is refused.
  expect(wayland.choose('win:1')).toBe(true);
  clock += 10_001;
  expect(wayland.take()).toBeNull();

  // X11 returns 3 sources; chooseSource shows the chooser.
  const x11 = new ShareChoice({
    getSources: async () => [fakeSource('s1', 'Display 1'), fakeSource('s2', 'Display 2'), fakeSource('s3', 'Display 3')],
    now: () => clock,
  });
  const xList = await x11.sources('screen');
  expect(xList).toHaveLength(3);

  let picked = '';
  let shown = 0;
  expect(await chooseSource(wList, async (sid) => { picked = sid; }, () => { shown += 1; })).toBe('chosen');
  expect([picked, shown]).toEqual(['win:1', 0]);

  picked = '';
  expect(await chooseSource(xList, async (sid) => { picked = sid; }, (list) => { shown = list.length; })).toBe('many');
  expect([picked, shown]).toEqual(['', 3]);
  expect(await chooseSource([], async () => {}, () => {})).toBe('none');
});

test('AskLive renders view, control, and multi-source chooser dialogs', () => {
  const viewAsk = renderToStaticMarkup(
    <AskLive name="Karim" want="view" sources={null} onAccept={() => {}} onPick={() => {}} onCancel={() => {}} />,
  );
  for (const word of ['Karim wants to see your screen.', 'Whole screen', 'One window', 'Share screen']) {
    expect(viewAsk, word).toContain(word);
  }

  const controlAsk = renderToStaticMarkup(
    <AskLive name="Karim" want="control" sources={null} onAccept={() => {}} onPick={() => {}} onCancel={() => {}} />,
  );
  for (const word of ['Karim wants to see and control your screen.', 'Your whole screen is shown.', 'Allow control']) {
    expect(controlAsk, word).toContain(word);
  }
  expect(controlAsk).not.toContain('One window');

  const multi = renderToStaticMarkup(
    <AskLive
      name="Karim" want="view"
      sources={[
        { id: '1', name: 'Display 1', picture: 'data:image/png;base64,1' },
        { id: '2', name: 'Display 2', picture: 'data:image/png;base64,2' },
        { id: '3', name: 'Display 3', picture: 'data:image/png;base64,3' },
      ]}
      onAccept={() => {}} onPick={() => {}} onCancel={() => {}}
    />,
  );
  for (const word of ['What do you want to show?', 'Display 1', 'Display 2', 'Display 3', 'shareGrid']) {
    expect(multi, word).toContain(word);
  }
});

test('LivePage, LiveBar, and CallBar run together; a window cannot be controlled', () => {
  const slow = renderToStaticMarkup(<LivePage app={app} view={baseView} />);
  for (const word of ['Karim&#x27;s screen', 'Slow pictures until Karim allows video', 'Control', 'Stop']) {
    expect(slow, word).toContain(word);
  }

  const statsPage = renderToStaticMarkup(
    <LivePage app={app} view={{ ...baseView, stats: { fps: 30, ms: 42 }, theirs: { screen: {} as MediaStreamTrack } }} />,
  );
  expect(statsPage).toContain('30 pictures/s · 42 ms');

  const winOnly = renderToStaticMarkup(
    <LivePage
      app={app}
      view={{ ...baseView, live: { ...live, theirs: { ...live.theirs, what: 'window' } }, theirs: { screen: {} as MediaStreamTrack } }}
    />,
  );
  expect(winOnly).toContain('Only one window is shown, so it cannot be controlled.');
  expect(winOnly).toContain('disabled=""');

  const viewingBar = renderToStaticMarkup(<LiveBar live={live} onStop={() => {}} />);
  for (const word of ['Karim&#x27;s screen is open', 'Back to the screen', 'Stop']) expect(viewingBar, word).toContain(word);

  const showingBar = renderToStaticMarkup(<LiveBar live={{ ...live, incoming: true }} onStop={() => {}} />);
  for (const word of ['Karim sees this screen', 'Stop']) expect(showingBar, word).toContain(word);
  expect(showingBar).not.toContain('Back to the screen');

  const callBar = renderToStaticMarkup(<CallBar call={call} />);
  expect(callBar).toContain('In a call with Karim');

  const onLive = moved(START, { live: true });
  expect([onLive.live, onLive.call, onLive.opened]).toEqual([true, false, true]);
  expect(moved(onLive, { call: true }).live).toBe(false);
  expect(moved(onLive, { tab: 'devices' }).live).toBe(false);
});

test('liveEndWords gives the right message for each end reason', () => {
  expect(liveEndWords('declined', 'Karim', false)).toBe('Karim did not allow it.');
  expect(liveEndWords('unpaired', 'Karim', false)).toBe("Update the app on Karim's device.");
  expect(liveEndWords('timeout', 'Karim', false)).toBe('Karim did not answer.');
  expect(liveEndWords('connection', 'Karim', true)).toBe('The connection was lost.');
  expect(liveEndWords('timeout', 'Karim', true)).toBe('');
});

test('applyLowLatency and liveStats use receiver target/hint and getStats deltas', () => {
  const withTarget: { jitterBufferTarget: number | null; playoutDelayHint?: number } = { jitterBufferTarget: 0.2 };
  applyLowLatency(withTarget);
  expect(withTarget.jitterBufferTarget).toBe(0);
  expect(withTarget.playoutDelayHint).toBe(undefined);

  const withHint: { playoutDelayHint?: number } = { playoutDelayHint: 0.5 };
  applyLowLatency(withHint);
  expect(withHint.playoutDelayHint).toBe(0);

  const first = liveStats([
    { type: 'inbound-rtp', kind: 'video', framesPerSecond: 29.6, jitterBufferDelay: 1.2, jitterBufferEmittedCount: 30 },
    { type: 'candidate-pair', state: 'succeeded', currentRoundTripTime: 0.015 },
  ]);
  expect(first).toEqual({ fps: 30, ms: 40, delay: 1.2, emitted: 30 });

  const second = liveStats([
    { type: 'inbound-rtp', kind: 'video', framesPerSecond: 58.2, jitterBufferDelay: 1.5, jitterBufferEmittedCount: 60 },
    { type: 'candidate-pair', state: 'succeeded', currentRoundTripTime: 0.008 },
  ], first!);
  expect(second).toEqual({ fps: 58, ms: 10, delay: 1.5, emitted: 60 });

  expect(liveStats([{ type: 'candidate-pair', state: 'succeeded', currentRoundTripTime: 0.01 }])).toBeNull();
});
