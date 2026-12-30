import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import type { AppState, CanEntry, NetState } from '../src/shared/api.ts';
import { mediaPath } from '../src/ui/call/peer.ts';
import { blockedWhy, reachOf } from '../src/ui/devices/blocked.ts';
import { connectionRows, connectionText } from '../src/ui/devices/connectionModel.ts';
import { knownDevices } from '../src/ui/devices/deviceModel.ts';
import type { Known } from '../src/ui/devices/deviceModel.ts';
import { Button, IconButton } from '../src/ui/parts/Button.tsx';
import sample from './sample-state.json';

const app = structuredClone(sample) as unknown as AppState;
const phone = { ...knownDevices(app.hub, app.nearby).find((d) => d.type === 'phone')!, name: 'Pixel', online: true, route: 'lan', through: '' } as Known;
const can: CanEntry = { id: phone.id, app: '3.6.0', control: true, picture: true, live: true, busy: false, old: false, rtt: 12, at: 1, ways: [] };
const way = (kind: string, more = {}) => ({ kind, addr: '192.168.1.7:7445', through: '', code: '', since: 0, ...more });
const withNet = (net: Partial<NetState>) => {
  const copy = structuredClone(app);
  copy.hub!.services.net = { on: true, state: 'ready', relays: 0, dht: true, nat: '', relayList: [], ...net };
  return copy;
};
const text = (device: Known, entry: CanEntry | undefined, state: AppState, media?: Parameters<typeof connectionRows>[3], usage?: string) =>
  connectionText(connectionRows(device, entry, state, media, usage));

test('a device on this network: its way, address and time, and no relay', () => {
  const said = text(phone, { ...can, ways: [way('lan'), way('tailnet', { addr: '100.64.0.2:7445' })] }, withNet({}));
  expect(said).toContain('Their address: 192.168.1.7:7445');
  expect(said).toContain('Answers in: 12 ms');
  expect(said).toContain('100.64.0.2:7445');
  expect(said).toContain('Relay for this device: Not needed');
  expect(said).toContain('Server in use: None');
  expect(said).toContain('Messages: Straight to this device');
});

test('through a node, and through a relay by UDP and port 443', () => {
  expect(text(phone, { ...can, ways: [way('reach', { addr: '', through: 'nas', code: 'AB12' })] }, withNet({}))).toContain('Passed on by: nas (AB12)');
  const directory = { state: 'ready' as const, source: { id: 'home-1', url: 'https://r.example', region: 'eu' }, masters: [], relays: [], caches: [], at: 0 };
  const by = (found: 'relay' | 'relay443') => text(phone, { ...can, ways: [way('internet')] }, withNet({ directory, links: [{ id: phone.id, way: found }] }), { relay: '203.0.113.5:3478' }, '3 GB of 50 GB this month');
  expect(by('relay')).toContain('home-1 over UDP');
  expect(by('relay443')).toContain('home-1 over port 443');
  expect(by('relay')).toContain('Server in use: home-1 · eu · https://r.example');
  expect(by('relay')).toContain('Used this month: 3 GB of 50 GB this month');
  expect(by('relay')).toContain('Through a relay at 203.0.113.5:3478');
});

test('away: the page and the tiles give the same reason, and say how messages go', () => {
  const gone = { ...phone, online: false, route: '' } as Known;
  expect(text(gone, undefined, withNet({ relays: 3 }))).toContain('Pixel is away. Messages wait until they are back.');
  expect(text(gone, undefined, withNet({ relays: 3 }))).toContain('Through 3 Nostr relays, up to 45 KB each');
  expect(text(gone, undefined, withNet({}))).toContain('Wait on this computer until they are back');
  const knocked = withNet({ knocked: [phone.id] });
  expect(text(gone, undefined, knocked)).toContain('Pixel is there, but no direct way and no relay works now.');
  const month = withNet({ knocked: [phone.id], relay: { state: 'refused', tunnel: false, why: 'month', till: Date.UTC(2027, 0, 1, 12) } });
  expect(reachOf(month, phone.id).reach).toBe('month');
  expect(text(gone, undefined, month)).toMatch(/month is used up\. Only messages reach Pixel until .*2027/);
});

test('each reason, the first that applies, and nothing for an older app', () => {
  const why = (feature: Parameters<typeof blockedWhy>[0], entry?: Partial<CanEntry>, device: Partial<Known> = {}) =>
    blockedWhy(feature, { ...phone, ...device } as Known, entry && { ...can, ...entry });
  expect(why('control', { control: false })).toContain('has not allowed control');
  expect(why('remote', { control: false })).toContain('Accessibility');
  expect(why('screen', { picture: false })).toContain('has not allowed pictures');
  expect(why('live', { control: false, picture: false })).toBeNull(); // viewing works without it
  expect(why('live', { busy: true })).toContain('shared already');
  expect(why('control', { control: false, old: true })).toBeNull();
  expect(why('control')).toBeNull(); // not asked yet
  expect(why('control', { control: false }, { type: 'desktop' })).toBeNull();
  expect(why('cast', undefined, { route: 'bluetooth' })).toContain('only reached by Bluetooth');
  expect(why('send', undefined, { route: 'bluetooth' })).toBeNull();
  expect(why('chat', undefined, { online: false })).toBeNull();
  expect(why('call', undefined, { online: false })).toContain('is away');
});

test('a button with a reason stays, is dimmed and says it', () => {
  let ran = 0;
  for (const html of [renderToStaticMarkup(<Button why="No way" onClick={() => { ran += 1; }}>Go</Button>), renderToStaticMarkup(<IconButton icon="call" label="Call" why="No way" />)]) {
    expect(html).toContain('aria-disabled="true"');
    expect(html).toContain('title="No way"');
    expect(html).not.toContain(' disabled');
  }
  const button = Button({ why: 'No way', onClick: () => { ran += 1; }, children: 'Go' });
  try { button.props.onClick(); } catch { /* there is no window to show the toast in */ }
  expect(ran).toBe(0);
});

test('the way of sound and pictures', () => {
  const report = (type: string) => [
    { id: 't', type: 'transport', selectedCandidatePairId: 'p' }, { id: 'p', type: 'candidate-pair', localCandidateId: 'l', remoteCandidateId: 'r' },
    { id: 'l', type: 'local-candidate', candidateType: 'host' }, { id: 'r', type: 'remote-candidate', candidateType: type, address: '203.0.113.5', port: 3478 },
  ];
  expect(mediaPath(report('host'))).toBe('direct');
  expect(mediaPath(report('relay'))).toEqual({ relay: '203.0.113.5:3478' });
  expect(mediaPath([])).toBeNull();
});
