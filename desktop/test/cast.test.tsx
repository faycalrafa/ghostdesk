import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import type { AppState, AvSession, Cast } from '../src/shared/api.ts';
import { SoundPage } from '../src/ui/av/SoundPage.tsx';
import { CastBar } from '../src/ui/cast/CastBar.tsx';
import { CastPage } from '../src/ui/cast/CastPage.tsx';
import { knownDevices } from '../src/ui/devices/deviceModel.ts';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const devices = knownDevices(app.hub, app.nearby);
const named = (name: string) => devices.find((device) => device.name === name)!;
const pixel = named('Pixel 8');

function casting(change: Partial<Cast>) {
  const next = structuredClone(app);
  Object.assign(next.hub!.services.cast!, change);
  return next;
}
const running: Partial<Cast> = {
  phase: 'casting', title: 'Holiday.mp4', playing: true, pos: 754_000, dur: 5_400_000, receivers: [{ id: pixel.id, name: 'Pixel 8', state: 'playing', why: '', error: '' }],
};

test('only devices that are online and trusted can be cast to', () => {
  const html = renderToStaticMarkup(<CastPage app={app} devices={devices} device={pixel} />);
  expect(html).toContain('ThinkPad X1');
  expect(html).not.toContain('Samira');
  expect(html).not.toContain('Nokia');
});

test('a failure says why', () => {
  const html = renderToStaticMarkup(<CastPage app={casting({ phase: 'failed', why: 'drm' })} devices={devices} device={pixel} />);
  expect(html).toContain('protects its videos');
});

test('a running cast has its controls here and in the bar', () => {
  const page = renderToStaticMarkup(<CastPage app={casting(running)} devices={devices} device={pixel} />);
  for (const word of ['Holiday.mp4', '12:34', '1:30:00', 'Pause', '-10 s', 'Remove', 'Also play on']) expect(page, word).toContain(word);
  const live = renderToStaticMarkup(<CastPage app={casting({ ...running, live: true })} devices={devices} device={pixel} />);
  expect(live).not.toContain('-10 s');
  expect(renderToStaticMarkup(<CastBar app={casting(running)} />)).toContain('Pixel 8 · 12:34');
  expect(renderToStaticMarkup(<CastBar app={app} />)).toBe('');
});

test('a computer lends its speakers only', () => {
  const html = renderToStaticMarkup(<SoundPage app={app} device={named('ThinkPad X1')} />);
  expect(html).toContain('Use as speaker');
  expect(html).not.toContain('Use as microphone');
  expect(html).toContain('lends its speakers only');
});

test('an open session shows its controls, an ended one its reason', () => {
  const session: AvSession = { channel: '7171717171717171', id: pixel.id, name: 'Pixel 8', mode: 'speaker', state: 'open', why: '', muted: false, volume: 62, all: true, facing: 'back', torch: false };
  const next = structuredClone(app);
  next.hub!.services.av!.sessions = [session, { ...session, channel: '7272727272727272', mode: 'camera', state: 'closed', why: 'declined' }];
  const html = renderToStaticMarkup(<SoundPage app={next} device={pixel} />);
  for (const word of ['62 %', 'Send all sound there', 'The request was not allowed.']) expect(html, word).toContain(word);
});
