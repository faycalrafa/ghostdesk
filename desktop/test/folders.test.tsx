import { expect, test } from 'bun:test';
import { renderToStaticMarkup } from 'react-dom/server';

import type { AppState, Visit } from '../src/shared/api.ts';
import { knownDevices } from '../src/ui/devices/deviceModel.ts';
import { Browse, whyText } from '../src/ui/folders/Browse.tsx';
import { Shares, readablePath, sharedWith } from '../src/ui/folders/Shares.tsx';
import sample from './sample-state.json';

const app = sample as unknown as AppState;
const devices = knownDevices(app.hub, app.nearby);
const pixel = devices.find((device) => device.name === 'Pixel 8')!;
const visit: Visit = {
  device: pixel.id, state: 'open', why: '', share: '5c5c5c5c5c5c5c5c', path: 'a/b', more: false, loading: false, working: false, note: '',
  shares: [{ id: '5c5c5c5c5c5c5c5c', name: 'Camera', level: 'full' }],
  entries: [{ name: 'z.jpg', dir: false, size: 1500, mtime: 1 }, { name: 'day', dir: true, size: 0, mtime: 1 }],
};

function browsing(change: Partial<Visit>, level: 'read' | 'add' | 'full' = 'full') {
  const next = structuredClone(app);
  next.hub!.services.folder!.visit = { ...visit, ...change, shares: [{ ...visit.shares[0]!, level }] };
  return renderToStaticMarkup(<Browse app={next} device={pixel} />);
}

test('a path is readable', () => {
  expect(readablePath('/home/karim/Pictures/Lisbon')).toBe('Home › Pictures › Lisbon');
  expect(readablePath('/mnt/disk/x')).toBe('mnt › disk › x');
  expect(readablePath('/home/karim')).toBe('Home');
});

test('a removed device that is still named does not count', () => {
  const share = { ...app.hub!.services.folder!.shares[0]!, devices: [pixel.id, 'f'.repeat(32)] };
  expect(sharedWith(share, devices).map((device) => device.name)).toEqual(['Pixel 8']);
  expect(renderToStaticMarkup(<Shares app={app} devices={devices} />)).toContain('Nobody can see this yet');
});

test('folders stand first, and the level decides what is offered', () => {
  const full = browsing({});
  expect(full.indexOf('>day<')).toBeLessThan(full.indexOf('z.jpg'));
  for (const word of ['Upload', 'New folder', 'Rename z.jpg', 'Delete z.jpg', 'Download z.jpg']) expect(full, word).toContain(word);
  const add = browsing({}, 'add');
  expect(add).toContain('Upload');
  expect(add).not.toContain('Delete z.jpg');
  const read = browsing({}, 'read');
  expect(read).toContain('Download z.jpg');
  for (const word of ['Upload<', 'New folder', 'Rename']) expect(read, word).not.toContain(word);
});

test('what went wrong has a sentence', () => {
  expect(browsing({ note: 'exists' })).toContain(whyText('exists'));
  expect(whyText('something new')).toBe(whyText('storage'));
  expect(browsing({ state: 'closed', why: 'unpaired' })).toContain('does not let this computer in');
});
