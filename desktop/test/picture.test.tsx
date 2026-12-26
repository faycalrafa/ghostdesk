import { expect, test } from 'bun:test';

import { t } from '../src/ui/i18n.ts';
import { FIT, bounded, fitted, pictureName, pictureWhy, zoomedAt } from '../src/ui/screen/zoom.ts';

const picture = { width: 2000, height: 1000 };
const frame = { width: 1000, height: 1000 };

test('a picture fits its frame and is never drawn larger than it is', () => {
  expect(fitted(picture, frame)).toEqual({ width: 1000, height: 500 });
  expect(fitted({ width: 300, height: 200 }, frame)).toEqual({ width: 300, height: 200 });
});

test('what lies under the pointer stays there', () => {
  const at = { x: 200, y: 0 };
  const view = zoomedAt(FIT, 2, at, picture, frame);
  expect(view).toEqual({ zoom: 2, x: -200, y: 0 });
  expect((at.x - view.x) / view.zoom).toBe(at.x);
  expect(zoomedAt(view, 0.1, at, picture, frame)).toEqual(FIT);
});

test('the zoom has limits and the picture keeps to its frame', () => {
  expect(zoomedAt(FIT, 100, { x: 0, y: 0 }, picture, frame).zoom).toBe(8);
  expect(bounded({ zoom: 2, x: 9000, y: -9000 }, picture, frame)).toEqual({ zoom: 2, x: 500, y: 0 });
});

test('every reason has a sentence, and a phone gets other help than a computer', () => {
  for (const why of ['permission', 'unavailable', 'slow', 'declined', 'timeout', 'full', 'unpaired', 'invalid', 'something new', '']) {
    for (const computer of [true, false]) expect(t(pictureWhy(why, computer), { name: 'X1' })).not.toMatch(/^desk\.|\{/);
  }
  expect(t(pictureWhy('permission', false), { name: 'Pixel 8' })).toContain('accessibility');
  expect(t(pictureWhy('permission', true), { name: 'X1' })).toContain('screen sharing');
  // A computer with GhostDesk 2.2 does not know the service and answers `unavailable`.
  expect(t(pictureWhy('unavailable', true), { name: 'X1' })).toContain('update');
  expect(t(pictureWhy('invalid', true), { name: 'X1' })).toBe('Update GhostDesk on X1.');
});

test('the name of the file has no signs that a folder would not take', () => {
  expect(pictureName('a/b:c', new Date(2026, 11, 26, 9, 4, 7))).toBe('GhostDesk a b c 2026-12-26 09.04.07.png');
});
