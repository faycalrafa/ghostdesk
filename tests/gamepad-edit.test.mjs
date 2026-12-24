import test from 'node:test';
import assert from 'node:assert/strict';
import { createDrafts, moveItem, scaleItem, snap } from '../web/gamepad-edit.js';
import { componentRect, defaultLayout, loadLayout, saveLayout } from '../web/gamepad-model.js';

const store = new Map();
globalThis.localStorage = {
  getItem: (key) => store.get(key) ?? null,
  setItem: (key, value) => store.set(key, String(value)),
  removeItem: (key) => store.delete(key),
};

const area = { width: 800, height: 400 };
const item = { x: 0.5, y: 0.5, scale: 1, visible: true };
const rect = (value) => componentRect('face', value, area);

test('a dragged component snaps to the 8px grid', () => {
  assert.equal(snap(11), 8);
  assert.equal(snap(13), 16);
  const moved = rect(moveItem(item, 'face', 13, -21, area));
  assert.ok(Math.abs(moved.left - snap(moved.left)) < 1e-6);
  assert.ok(Math.abs(moved.top - snap(moved.top)) < 1e-6);
});

test('a dragged component stays inside the screen and below the edit bar', () => {
  const corner = moveItem(item, 'face', -5000, 5000, area);
  assert.equal(rect(corner).left, 0);
  assert.equal(rect(corner).top, area.height - rect(corner).height);
  assert.ok(corner.x >= 0 && corner.x <= 1 && corner.y >= 0 && corner.y <= 1);
  const avoid = { left: 200, right: 600, top: 12, bottom: 66 };
  assert.ok(rect(moveItem(item, 'face', 0, -5000, area, { avoid })).top >= avoid.bottom);
  assert.equal(rect(moveItem(item, 'face', -5000, -5000, area, { avoid })).top, 0);
});

test('scaling moves in steps of 0.1 between 0.6 and 1.8', () => {
  assert.equal(scaleItem(item, 0.1).scale, 1.1);
  assert.equal(scaleItem({ ...item, scale: 1.8 }, 0.1).scale, 1.8);
  assert.equal(scaleItem({ ...item, scale: 0.6 }, -0.1).scale, 0.6);
});

test('reset then cancel leaves the stored layout alone', () => {
  store.clear();
  const stored = defaultLayout('xbox', 'portrait');
  stored.face = { x: 0.4, y: 0.4, scale: 1.3, visible: false };
  saveLayout('xbox', 'portrait', stored);
  const drafts = createDrafts('xbox');
  drafts.reset('portrait');
  assert.deepEqual(drafts.get('portrait'), defaultLayout('xbox', 'portrait'));
  assert.deepEqual(loadLayout('xbox', 'portrait'), stored);
});

test('save stores every orientation that changed and only those', () => {
  store.clear();
  const drafts = createDrafts('generic');
  drafts.get('portrait').face = { ...item, scale: 1.2 };
  drafts.get('landscape');
  drafts.save();
  assert.equal(store.size, 1);
  drafts.get('landscape').dpad = { ...item, visible: false };
  drafts.save();
  assert.equal(store.size, 2);
  assert.equal(loadLayout('generic', 'portrait').face.scale, 1.2);
  assert.equal(loadLayout('generic', 'landscape').dpad.visible, false);
});
