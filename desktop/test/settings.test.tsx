import { afterEach, beforeEach, expect, test } from 'bun:test';
import { existsSync, mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { renderToStaticMarkup } from 'react-dom/server';

import { UNIT, setStartAtLogin, startsAtLogin } from '../src/main/autostart.ts';
import { ownAddresses } from '../src/main/system.ts';
import type { AppState } from '../src/shared/api.ts';
import { reportText } from '../src/ui/settings/About.tsx';
import { accountProblem } from '../src/ui/settings/AccountDialog.tsx';
import { nodeLine } from '../src/ui/settings/Node.tsx';
import { lineWords } from '../src/ui/settings/NodeLog.tsx';
import { Traffic, trafficWords } from '../src/ui/settings/Traffic.tsx';
import type { TrafficRow } from '../src/shared/api.ts';
import { directUrl, portOk } from '../src/ui/settings/DirectLink.tsx';
import { buildCall, codeFrom, codeLink, faceOf, shownAnswer } from '../src/main/calls.ts';
import { FACES_KEPT, faceUrl } from '../src/ui/parts/Face.ts';
import { cut, moved, withoutMetadata } from '../src/ui/settings/FaceDialog.tsx';
import { QrCode } from '../src/ui/parts/QrCode.tsx';
import { codeReady, groupedCode } from '../src/ui/devices/FindPerson.tsx';
import { relayLines } from '../src/ui/settings/Internet.tsx';
import { ServerAskDialog, Servers, isServerLink, serverHost, serverStatusText } from '../src/ui/settings/Servers.tsx';
import { ServerSheet } from '../src/ui/settings/ServerPeople.tsx';
import { DeviceList } from '../src/ui/devices/DeviceList.tsx';
import { stateLine } from '../src/ui/devices/deviceModel.ts';
import type { ServerState } from '../src/shared/api.ts';
import { PAGES, SettingsPage, pageOf } from '../src/ui/settings/Settings.tsx';
import { updateLine } from '../src/ui/settings/Updates.tsx';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
let dir = '';
let entry = '';
beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), 'ghostdesk-desktop-'));
  entry = join(dir, 'autostart/ghostdesk.desktop');
});
afterEach(() => rmSync(dir, { recursive: true, force: true }));

/** A systemd of its own: no test touches the one of this computer. */
function systemd(state: string, broken: string[] = []) {
  const asked: string[] = [];
  const run = async (program: string, args: string[]) => {
    expect(program).toBe('systemctl');
    const [, action = '', unit] = args;
    asked.push(action);
    if (action !== 'daemon-reload') expect(unit).toBe(UNIT);
    if (action === 'is-enabled') return { code: state === 'enabled' ? 0 : 1, out: state };
    if (broken.includes(action)) return { code: 1, out: '' };
    if (action === 'disable') state = 'disabled';
    if (action === 'enable' || action === 'reenable') state = 'enabled';
    return { code: 0, out: '' };
  };
  return { run, asked };
}

test('the user service is switched where systemd knows it', async () => {
  const { run, asked } = systemd('disabled', ['reenable']);
  expect(await startsAtLogin(run, entry)).toBe(false);
  await setStartAtLogin(true, run, entry);
  expect(await startsAtLogin(run, entry)).toBe(true);
  expect(asked).toEqual(['is-enabled', 'is-enabled', 'daemon-reload', 'reenable', 'enable', 'is-enabled']);
  await setStartAtLogin(false, run, entry);
  expect(await startsAtLogin(run, entry)).toBe(false);
  expect(existsSync(entry)).toBe(false);
});

test('without it an entry in the autostart folder does the same', async () => {
  const { run } = systemd('not-found');
  await setStartAtLogin(true, run, entry);
  expect(readFileSync(entry, 'utf8')).toMatch(/^Exec=\S*ghostdesk up$/m);
  expect(await startsAtLogin(run, entry)).toBe(true);
  await setStartAtLogin(false, run, entry);
  expect(existsSync(entry)).toBe(false);
});

test('a switch that failed says so', async () => {
  let said = '';
  await setStartAtLogin(false, systemd('enabled', ['disable']).run, entry).catch((error: Error) => { said = error.message; });
  expect(said).toContain('could not be changed');
});

test('every page of the settings can be drawn', () => {
  expect(PAGES.map((page) => page.id)).toEqual(['account', 'privacy', 'link', 'internet', 'code', 'node', 'startup', 'updates', 'about']);
  for (const page of PAGES) {
    const html = renderToStaticMarkup(<SettingsPage app={app} page={page} />);
    expect(html.length, page.id).toBeGreaterThan(400);
    expect(html + page.text(app), page.id).not.toMatch(/(desk|hub)\.[a-z]+\.?[a-z]*[<"]/i);
  }
});

test('the About page names TailRemote and Lewis Orton', () => {
  const about = PAGES.find((one) => one.id === 'about')!;
  const html = renderToStaticMarkup(<SettingsPage app={app} page={about} />);
  expect(html).toContain('TailRemote');
  expect(html).toContain('Lewis Orton');
});

test('the session code is hidden until it is asked for', () => {
  const link = renderToStaticMarkup(<SettingsPage app={app} page={PAGES[2]!} />);
  expect(link).not.toContain('A3K9M7');
  expect(link).toContain('192.168.1.42:7444');
  expect(directUrl('10.0.0.2', 7444, 'A3K9M7')).toBe('http://10.0.0.2:7444/t/A3K9M7');
  expect(reportText(app)).not.toMatch(/A3K9M7|192\.168|tail9a2f/);
});

test('ports and accounts are checked as the host does it', () => {
  expect(['1024', '7444', '65535'].every(portOk)).toBe(true);
  for (const bad of ['', '80', '1023', '7442', '7443', '17581', '65536', '74.4', '0x1F90']) expect(portOk(bad), bad).toBe(false);
  expect(accountProblem('k', 'another horse', 'another horse')).toBe('desk.userLength');
  expect(accountProblem('karim', 'short', 'short')).toBe('desk.passkeyLength');
  expect(accountProblem('karim', 'another horse', 'another hors')).toBe('desk.passkeyRepeat');
  expect(accountProblem('karim', 'another horse', 'another horse')).toBe('');
});

test('the update line follows the state', () => {
  const with_ = (update: object) => updateLine({ ...app, status: { ...app.status!, update: { ...app.status!.update, ...update } } });
  expect(with_({})).toBe('v2.3.0');
  expect(with_({ state: 'available', available: '2.4.0' })).toBe('Version 2.4.0 is ready to install');
  expect(with_({ state: 'downloading', available: '2.4.0' })).toBe('Downloading…');
});

test('addresses of the local network come first, those of containers last', () => {
  const ip = (address: string, internal = false) => [{ address, family: 'IPv4', internal }];
  expect(ownAddresses({ lo: ip('127.0.0.1', true), docker0: ip('172.17.0.1'), tailscale0: ip('100.91.14.8'), wlan0: ip('192.168.1.42') }))
    .toEqual(['192.168.1.42', '100.91.14.8', '172.17.0.1']);
});

test('a QR code is asked for by its kind and drawn with a quiet zone', () => {
  expect(buildCall('qrShow', ['d'])).toEqual({ path: '/api/nearby/qr', method: 'POST', body: { kind: 'd' } });
  expect(buildCall('qrHide', ['f']).path).toBe('/api/nearby/qr-hide');
  expect(() => buildCall('qrShow', ['x'])).toThrow();
  const svg = renderToStaticMarkup(<QrCode rows={['10', '01']} label="QR code to add Karim" />);
  expect(svg).toContain('viewBox="0 0 10 10"');
  expect(svg).toContain('M4 4h1v1h-1zM5 5h1v1h-1z');
  expect(svg).toContain('role="img"');
});

test('the node page follows the switch, and its log speaks in words', () => {
  const page = PAGES.find((one) => one.id === 'node')!;
  const html = renderToStaticMarkup(<SettingsPage app={app} page={page} />);
  expect(html).toContain('Office server');
  expect(html).toContain('<progress');
  expect(nodeLine(app)).toBe('On · 3 messages waiting');
  const off = { ...app, hub: { ...app.hub!, services: { ...app.hub!.services, node: { ...app.hub!.services.node!, on: false, chores: undefined, check: undefined, listed: undefined, log: [] } } } };
  const quiet = renderToStaticMarkup(<SettingsPage app={off} page={page} />);
  expect(nodeLine(off)).toBe('Off');
  expect(quiet).toContain('Nothing happened yet.');
  expect(quiet).toContain('Use this computer as a node');
  expect(quiet).not.toContain('<progress');
  expect(lineWords({ at: 1, ev: 'delivered', device: '3FHD-8PLM' }, app.hub)).toBe('Delivered to Karim’s Galaxy');
  expect(lineWords({ at: 1, ev: 'refused', why: 'limit' }, app.hub)).toBe('Refused: over the limit');
  expect(lineWords({ at: 1, ev: 'passing', device: 'AAAA-BBBB' }, app.hub)).toBe('Passing a connection on for AAAA-BBBB');
  expect(lineWords({ at: 1, ev: 'unfit', why: 'ports' }, app.hub)).toBe('Turned off: The router lets nothing in.');
});

test('the node page shows chores, check results, failed reason, and running progress', () => {
  const page = PAGES.find((one) => one.id === 'node')!;
  const html = renderToStaticMarkup(<SettingsPage app={app} page={page} />);
  expect(html).toContain('Keep messages for others');
  expect(html).toContain('Relay connections for others');
  expect(html).toContain('Messages only');
  expect(html).toContain('The router lets nothing in.');
  expect(html).toContain('Forward UDP ports 3478 and 49160 to 49223');
  expect(html).toMatch(/disabled=""[^>]*>|<input[^>]*disabled=""[^>]*role="switch"|role="switch"[^>]*disabled=""/);
  const relayOnly = {
    ...app, hub: { ...app.hub!, services: { ...app.hub!.services, node: { ...app.hub!.services.node!, on: false, chores: { cache: { on: false, allowed: true }, relay: { on: true, allowed: true } } } } },
  };
  expect(nodeLine(relayOnly)).toBe('Relay');
  const running = {
    ...app, hub: { ...app.hub!, services: { ...app.hub!.services, node: { ...app.hub!.services.node!, on: false, check: { state: 'running' as const, at: 0, tier: 'none' as const, wan: true, items: [{ id: 'disk', ok: true, value: '90 MB/s' }, { id: 'memory', ok: true, value: '2 GB' }] } } } },
  };
  const runningHtml = renderToStaticMarkup(<SettingsPage app={running} page={page} />);
  expect(runningHtml).toContain('Checking…');
  expect(runningHtml).toContain('value="2"');
  expect(runningHtml).toContain('max="7"');
  const none = {
    ...app, hub: { ...app.hub!, services: { ...app.hub!.services, node: { ...app.hub!.services.node!, on: false, chores: { cache: { on: false, allowed: false }, relay: { on: false, allowed: false } }, check: { state: 'none' as const, at: 0, tier: 'none' as const, wan: false, items: [] } } } },
  };
  const noneHtml = renderToStaticMarkup(<SettingsPage app={none} page={page} />);
  expect(noneHtml).toContain('Not checked yet');
  expect(noneHtml).toContain('Check this computer first.');
});

test('the calls of the node are checked', () => {
  expect(buildCall('nodeSet', [{ on: true }])).toEqual({ path: '/api/hub/node/set', method: 'POST', body: { on: true } });
  expect(buildCall('nodeSet', [{ relay: true }])).toEqual({ path: '/api/hub/node/set', method: 'POST', body: { relay: true } });
  expect(buildCall('nodeSet', [{ limit: 1000 }]).body).toEqual({ limit: 1000 });
  expect(buildCall('nodeSet', [{ monthGb: 500 }]).body).toEqual({ monthGb: 500 });
  expect(buildCall('nodeCheck', [])).toEqual({ path: '/api/hub/node/check', method: 'POST', body: {} });
  expect(buildCall('nodeClear', []).path).toBe('/api/hub/node/clear');
  expect(buildCall('nodeLog', [5]).body).toEqual({ before: 5 });
  for (const bad of [{}, { limit: 100 }, { monthGb: 100 }, { on: 'yes' }, { relay: 'yes' }, { relay: 1 }]) expect(() => buildCall('nodeSet', [bad])).toThrow();
  expect(shownAnswer('nodeCheck', { ok: true, extra: 1 })).toEqual({ channel: undefined, transfer: undefined, pairing: undefined, ok: true });
  expect(buildCall('nodeTraffic', [])).toEqual({ path: '/api/hub/node/traffic', method: 'POST', body: {} });
  const traffic = { rows: [], rate: { in: 12, out: 34 } };
  expect(shownAnswer('nodeTraffic', traffic)).toEqual(traffic);
});

test('traffic words cover each kind, way and status, and keep unknown words', () => {
  expect(trafficWords({ kind: 'relay', content: 'stream', via: 'relay', link: '203.0.113.7:3478', status: 'active' }))
    .toEqual({ icon: 'call', content: 'Encrypted connection', via: 'Relay', status: 'Active' });
  expect(trafficWords({ kind: 'keep', content: 'message', via: 'lan', link: '', status: 'waiting' }))
    .toEqual({ icon: 'chat', content: 'Sealed message', via: 'Local network', status: 'Waiting' });
  expect(trafficWords({ kind: 'deliver', content: 'message', via: 'master', link: 'master-eu-1', status: 'delivered' }))
    .toEqual({ icon: 'chat', content: 'Sealed message', via: 'Through master-eu-1', status: 'Delivered' });
  expect(trafficWords({ kind: 'pass', content: 'stream', via: 'tailnet', link: '', status: 'ended' }))
    .toEqual({ icon: 'node', content: 'Encrypted connection', via: 'Tailscale', status: 'Ended' });
  expect(trafficWords({ kind: 'pass', content: 'stream', via: 'bluetooth', link: '', status: 'refused' }).via).toBe('Bluetooth');
  expect(trafficWords({ kind: 'pass', content: 'stream', via: 'internet', link: '', status: 'expired' }).via).toBe('Internet');
  expect(trafficWords({ kind: 'pass', content: 'stream', via: 'bluetooth', link: '', status: 'refused' }).status).toBe('Refused');
  expect(trafficWords({ kind: 'pass', content: 'stream', via: 'internet', link: '', status: 'expired' }).status).toBe('Expired');
  expect(trafficWords({ kind: 'mystery', content: 'packet', via: 'satellite', link: '', status: 'queued' }))
    .toEqual({ icon: 'node', content: 'packet', via: 'satellite', status: 'queued' });
});

test('the traffic card handles empty, 9 rows, ended dim, and hides when chores are off', () => {
  const emptyHtml = renderToStaticMarkup(<Traffic />);
  expect(emptyHtml).toContain('Traffic now');
  expect(emptyHtml).toContain('Nothing is being carried.');
  expect(emptyHtml).toContain('0 active');
  expect(emptyHtml).not.toContain('Show all');

  const rows: TrafficRow[] = Array.from({ length: 9 }, (_, i) => ({
    id: i + 1,
    kind: i === 0 ? 'relay' : 'keep',
    peer: { name: `Peer ${i + 1}`, code: `CODE-000${i}` },
    other: i === 0 ? { name: '', code: 'DEST-9999' } : null,
    content: i === 0 ? 'stream' : 'message',
    via: i === 0 ? 'relay' : i === 1 ? 'master' : 'lan',
    link: i === 0 ? '203.0.113.7:3478' : i === 1 ? 'master-eu-1' : '',
    in: 1024,
    out: 2048,
    status: i === 8 ? 'ended' : i === 0 ? 'active' : 'waiting',
    since: 1798271000000,
  }));
  const manyHtml = renderToStaticMarkup(<Traffic initial={{ rows, rate: { in: 1024, out: 2048 } }} />);
  expect(manyHtml).toContain('1 active');
  expect(manyHtml).toContain('Peer 1 → DEST-9999');
  expect(manyHtml).toContain('203.0.113.7:3478');
  expect(manyHtml).toContain('class="selectable">master-eu-1</span>');
  expect(manyHtml).toContain('Peer 8');
  expect(manyHtml).not.toContain('Peer 9');
  expect(manyHtml).toContain('Show all');

  const endedHtml = renderToStaticMarkup(<Traffic initial={{ rows: [rows[8]!], rate: { in: 0, out: 0 } }} />);
  expect(endedHtml).toContain('class="row dim"');
  expect(endedHtml).toContain('Ended');

  const page = PAGES.find((one) => one.id === 'node')!;
  const choresOff = {
    ...app,
    hub: {
      ...app.hub!,
      services: {
        ...app.hub!.services,
        node: {
          ...app.hub!.services.node!,
          on: false,
          chores: { cache: { on: false, allowed: true }, relay: { on: false, allowed: true } },
        },
      },
    },
  };
  expect(renderToStaticMarkup(<SettingsPage app={choresOff} page={page} />)).not.toContain('Traffic now');
  expect(renderToStaticMarkup(<SettingsPage app={app} page={page} />)).toContain('Traffic now');
});

test('the node page shows monthly relay limit picker when relay is on or monthGb is present', () => {
  const page = PAGES.find((one) => one.id === 'node')!;
  const withMonth = {
    ...app,
    hub: { ...app.hub!, services: { ...app.hub!.services, node: { ...app.hub!.services.node!, monthGb: 500 as const, monthUsed: 1000 } } },
  };
  const html = renderToStaticMarkup(<SettingsPage app={withMonth} page={page} />);
  expect(html).toContain('At most each month');
  expect(html).toContain('500');
  expect(html).toContain('200');
  expect(html).toContain('50');
});

test('the Internet page follows the switch, shows the directory, and handles no master', () => {
  const page = PAGES.find((one) => one.id === 'internet')!;
  const net = { on: true, state: 'ready', relays: 4, dht: true, nat: 'open', relayList: ['wss://relay.example'] } as const;
  const old = { ...app, hub: { ...app.hub!, services: { ...app.hub!.services, net: { ...net, relayList: [...net.relayList] } } } };
  const html = renderToStaticMarkup(<SettingsPage app={old} page={page} />);
  expect(html).toContain('Reach me over the internet');
  expect(html).toContain('Ready');
  expect(html).toContain(old.hub.self.code);
  expect(html).not.toContain('What this computer uses now');
  expect(page.text(old)).toBe('On');
  const withDir = { ...app, hub: { ...app.hub!, services: { ...app.hub!.services, net: { ...net, relayList: [...net.relayList], directory: app.hub!.services.net!.directory! } } } };
  const dirHtml = renderToStaticMarkup(<SettingsPage app={withDir} page={page} />);
  expect(dirHtml).toContain('Servers');
  expect(dirHtml).toContain('What this computer uses now');
  expect(dirHtml).toContain('master-eu-1 · eu-west');
  expect(dirHtml).toContain('203.0.113.7:3478');
  expect(dirHtml).toContain('12 ms');
  expect(dirHtml).toContain('No answer');
  expect(dirHtml).toContain('lo-1a2b3c');
  const noMaster = { ...app, hub: { ...app.hub!, services: { ...app.hub!.services, net: { ...net, relayList: [...net.relayList], directory: { state: 'none' as const, source: null, masters: [], relays: [], caches: [], at: 1 } } } } };
  expect(renderToStaticMarkup(<SettingsPage app={noMaster} page={page} />)).toContain('No master server is online.');
  const without = renderToStaticMarkup(<SettingsPage app={{ ...old, nearby: { ...app.nearby!, account: null } }} page={page} />);
  expect(without).toContain('Set a username and passkey first.');
  expect(page.text(app)).toBe('Off');
});

test('a device code is grouped, dashes or not, and the calls of the search are checked', () => {
  expect(groupedCode('3f9a-0b1c 22ee4d5f99')).toBe('3F9A-0B1C-22EE-4D5F');
  expect(codeReady('3f9a0b1c22ee4d5f')).toBe(true);
  expect(codeReady('3f9a0b1c')).toBe(false);
  expect(relayLines(' wss://a.example \n\nwss://b.example:8443\n')).toEqual(['wss://a.example', 'wss://b.example:8443']);
  expect(buildCall('netFind', ['karim', '3F9A-0B1C-22EE-4D5F']).path).toBe('/api/hub/net/find');
  expect(buildCall('netSet', [{ relays: [] }]).body).toEqual({ relays: [] });
  expect(() => buildCall('netSet', [{}])).toThrow();
});

test('the code that finds a person: its calls, its link, the clipboard and what the page gets back', () => {
  expect(buildCall('netCode', [])).toEqual({ path: '/api/hub/net/code', method: 'POST', body: {}, timeoutMs: 20_000 });
  expect(buildCall('netOpen', ['lightsout://me/AQ'])).toEqual({ path: '/api/hub/net/open', method: 'POST', body: { text: 'lightsout://me/AQ' }, timeoutMs: 20_000 });
  for (const bad of ['', 'x'.repeat(1025), 5]) expect(() => buildCall('netOpen', [bad])).toThrow();
  expect(codeLink(['ghostdesk-desktop', '--x', 'lightsout://me/AQ'])).toBe('lightsout://me/AQ');
  expect(codeLink(['ghostdesk-desktop', 'https://example.org'])).toBe('');
  expect(codeFrom(' lightsout://me/AQ\n')).toBe('lightsout://me/AQ');
  expect(() => codeFrom('a shopping list')).toThrow('There is no Lightsout code in the clipboard.');
  expect(shownAnswer('netOpen', { found: { id: 'a' } })).toEqual({ found: { id: 'a' } });
  expect(shownAnswer('qrShow', { text: 't', rows: ['1'] })).toEqual({ text: 't', rows: ['1'] });
  expect(shownAnswer('nearbySend', { transfer: 't', other: 1 })).toEqual({ channel: undefined, transfer: 't', pairing: undefined, ok: undefined });
});

test('a picture of a person: its calls are checked, and it goes out without metadata', () => {
  const person = 'a'.repeat(32);
  expect(faceOf(person)).toEqual({ path: `/api/hub/face/${person}`, method: 'GET' });
  expect(faceOf('self').path).toBe('/api/hub/face/self');
  expect(() => faceOf('../state')).toThrow();
  expect(buildCall('faceSet', ['/9j/AAAA'])).toEqual({ path: '/api/hub/face/set', method: 'POST', body: { data: '/9j/AAAA' } });
  expect(buildCall('faceClear', []).path).toBe('/api/hub/face/clear');
  for (const bad of ['', 'iVBORw0K', `/9j/${'A'.repeat(65_536)}`, 5]) expect(() => buildCall('faceSet', [bad])).toThrow();
  const segment = (marker: number) => [0xff, marker, 0, 4, 1, 2];
  const jpeg = new Uint8Array([0xff, 0xd8, ...segment(0xe0), ...segment(0xe1), ...segment(0xe2), ...segment(0xfe), ...segment(0xdb), 0xff, 0xda, 7, 0xff, 0xd9]);
  expect([...withoutMetadata(jpeg)]).toEqual([0xff, 0xd8, ...segment(0xe0), ...segment(0xdb), 0xff, 0xda, 7, 0xff, 0xd9]);
});

test('the square never leaves the chosen picture', () => {
  const size = { w: 800, h: 600 };
  const view = { x: 400, y: 300, zoom: 1 };
  expect(cut(size, view)).toEqual({ x: 100, y: 0, side: 600 });
  expect(cut(size, moved(size, view, 10_000, 10_000))).toEqual({ x: 0, y: 0, side: 600 });
  expect(cut(size, moved(size, view, -10_000, 0))).toEqual({ x: 200, y: 0, side: 600 });
  expect(cut(size, moved(size, view, 0, 0, 9))).toEqual({ x: 325, y: 225, side: 150 });
});

test('200 changes of a picture and more leave at most 200 object URLs', async () => {
  const live = new Set<string>();
  const { createObjectURL, revokeObjectURL } = URL;
  const before = (globalThis as { window?: unknown }).window;
  let made = 0;
  URL.createObjectURL = () => { const url = `blob:${made++}`; live.add(url); return url; };
  URL.revokeObjectURL = (url) => { live.delete(url); };
  Object.assign(globalThis, { window: { ghostdesk: { face: async () => new Uint8Array([0xff, 0xd8, 0xff]) } } });
  try {
    for (let n = 0; n < 250; n++) await faceUrl('self', n.toString(16).padStart(64, '0'));
    expect(made).toBe(250);
    expect(live.size).toBe(FACES_KEPT);
    expect(await faceUrl('self', (249).toString(16).padStart(64, '0'))).toBe('blob:249');
    expect(made).toBe(250);
  } finally {
    Object.assign(URL, { createObjectURL, revokeObjectURL });
    Object.assign(globalThis, { window: before });
  }
});

test('server calls, links, status lines, sheet, notice and relay route words', () => {
  const link = 'lightsout://server?v=1&u=wss%3A%2F%2Frelay.example.com%3A8443%2Fws&c=CODE1234';
  expect(isServerLink(link)).toBe(true);
  expect(isServerLink('lightsout://me/AQ')).toBe(false);
  expect(serverHost(link)).toBe('relay.example.com:8443');
  expect(serverHost('lightsout://server?v=1&u=ws%3A%2F%2Frelay.example.com')).toBe('');

  expect(buildCall('serverAdd', [link])).toEqual({ path: '/api/hub/net/server-add', method: 'POST', body: { link } });
  expect(buildCall('serverRemove', ['home-1'])).toEqual({ path: '/api/hub/net/server-remove', method: 'POST', body: { id: 'home-1' } });
  expect(buildCall('serverFriends', ['home-1', true])).toEqual({ path: '/api/hub/net/server-friends', method: 'POST', body: { id: 'home-1', on: true } });
  expect(buildCall('serverPeople', ['home-1'])).toEqual({ path: '/api/hub/net/server-people', method: 'POST', body: { id: 'home-1' } });
  expect(buildCall('serverInvite', ['home-1', 3, 14])).toEqual({ path: '/api/hub/net/server-invite', method: 'POST', body: { id: 'home-1', uses: 3, days: 14 } });
  expect(buildCall('serverUninvite', ['home-1', 'abcd1234'])).toEqual({ path: '/api/hub/net/server-uninvite', method: 'POST', body: { id: 'home-1', code: 'abcd1234' } });
  const dev = 'a'.repeat(32);
  expect(buildCall('serverDrop', ['home-1', dev])).toEqual({ path: '/api/hub/net/server-drop', method: 'POST', body: { id: 'home-1', device: dev } });
  for (const bad of ['lightsout://me/AQ', '']) expect(() => buildCall('serverAdd', [bad])).toThrow();
  expect(() => buildCall('serverInvite', ['home-1', 51, 7])).toThrow();
  expect(() => buildCall('serverInvite', ['home-1', 1, 91])).toThrow();
  expect(() => buildCall('serverDrop', ['home-1', 'short'])).toThrow();
  expect(shownAnswer('serverInvite', { code: 'x', till: 1, link, rows: ['1'] })).toEqual({ code: 'x', till: 1, link, rows: ['1'] });

  const srv: ServerState = {
    id: 'home-1', url: 'wss://relay.example.com/ws', apiUrl: 'https://relay.example.com',
    region: 'eu', by: '', friends: true, role: 'owner', state: 'up', retryAt: 0,
  };
  const emptyHtml = renderToStaticMarkup(<Servers app={{ ...app, hub: { ...app.hub!, services: { ...app.hub!.services, net: { ...app.hub!.services.net!, servers: [] } } } }} />);
  expect(emptyHtml).toContain('No server yet');
  expect(emptyHtml).toContain('What a server sees');
  expect(pageOf('servers').title).toBe('desk.servers');

  const relayMonth = { state: 'refused' as const, tunnel: false, why: 'month' as const, till: 1798761600 };
  expect(serverStatusText({ ...srv, state: 'private' }, undefined, '')).toBe('Private');
  expect(serverStatusText({ ...srv, state: 'up' }, undefined, '')).toBe('Connected');
  expect(serverStatusText({ ...srv, state: 'off' }, undefined, '')).toBe('Not reachable');
  expect(serverStatusText({ ...srv, id: 'master-eu-1' }, relayMonth, 'master-eu-1')).toContain('Month used up until');

  const withServers = {
    ...app,
    hub: {
      ...app.hub!,
      services: {
        ...app.hub!.services,
        net: {
          ...app.hub!.services.net!,
          relay: relayMonth,
          servers: [
            srv,
            { ...srv, id: 'friend-srv', region: 'eu-west', by: 'f'.repeat(32), role: 'friend' as const, state: 'private' as const },
          ],
        },
      },
    },
  };
  const listHtml = renderToStaticMarkup(<Servers app={withServers} />);
  expect(listHtml).toContain('home-1 · eu');
  expect(listHtml).toContain('Connected');
  expect(listHtml).toContain('Private');
  expect(listHtml).toContain('From ');
  expect(listHtml).toContain('Add a server');

  const sheetHtml = renderToStaticMarkup(<ServerSheet app={withServers} server={srv} onClose={() => {}} onRemove={() => {}} />);
  expect(sheetHtml).toContain('My friends may use it');
  expect(sheetHtml).toContain('Invite somebody');
  expect(sheetHtml).toContain('Remove home-1');

  const askHtml = renderToStaticMarkup(<ServerAskDialog link={link} onClose={() => {}} />);
  expect(askHtml).toContain('Add relay.example.com:8443?');
  expect(askHtml).toContain('It cannot read anything.');

  const noticeHtml = renderToStaticMarkup(<DeviceList app={withServers} devices={[]} chosen="" />);
  expect(noticeHtml).toContain('Your server&#x27;s traffic for this month is used up. Direct connections still work.');

  const baseDev = {
    id: '1'.repeat(32), code: '1111', name: 'Phone', type: 'phone', form: 'phone', relation: 'own' as const,
    online: true, remote: false, route: 'relay', removed: false, mismatch: false, lookalike: false, user: '',
  };
  expect(stateLine(baseDev)).toContain('Through a relay');
  expect(stateLine({ ...baseDev, route: 'relay443' })).toContain('Through a relay (port 443)');
});
