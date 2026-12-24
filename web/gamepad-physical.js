/* A physical controller paired with the phone. The Android app reports its state through
 * window.__ghostdeskController; this decides when it takes over and what counts as pressed. */
import { BUTTON_BITS } from './gamepad-model.js';

const TRIGGER_HELD = 0.5;
const NOTICE_MS = 5000;

const number = (value, min, max) => (Number.isFinite(value) ? Math.max(min, Math.min(max, value)) : 0);
const moved = ({ x, y }) => x !== 0 || y !== 0;

function parse(message) {
  return {
    buttons: (message.buttons || 0) & 0x7fff,
    left: { x: number(message.lx, -1, 1), y: number(message.ly, -1, 1) },
    right: { x: number(message.rx, -1, 1), y: number(message.ry, -1, 1) },
    lt: number(message.lt, 0, 1),
    rt: number(message.rt, 0, 1),
  };
}

/* The same shape as an on-screen snapshot, plus how far each trigger is pulled. */
function toSnapshot({ buttons, left, right, lt, rt }) {
  const held = new Set(BUTTON_BITS.filter((_, bit) => buttons & (1 << bit)));
  if (lt >= TRIGGER_HELD) held.add('l2');
  if (rt >= TRIGGER_HELD) held.add('r2');
  return { held, left, right, lt, rt };
}

export function createPhysicalPad({ isActive, isPaused, onFirstPress, onInput, onLost }) {
  const rest = parse({});
  let raw = rest;
  let connected = false;
  let blocked = { buttons: 0 };

  /* Whatever is held now stays ignored until it has been let go. */
  function interrupt() {
    blocked = {
      buttons: blocked.buttons | raw.buttons,
      left: blocked.left || moved(raw.left),
      right: blocked.right || moved(raw.right),
      lt: blocked.lt || raw.lt > 0,
      rt: blocked.rt || raw.rt > 0,
    };
  }

  function settle() {
    blocked = {
      buttons: blocked.buttons & raw.buttons,
      left: blocked.left && moved(raw.left),
      right: blocked.right && moved(raw.right),
      lt: blocked.lt && raw.lt > 0,
      rt: blocked.rt && raw.rt > 0,
    };
  }

  return {
    isConnected: () => connected,
    interrupt,
    receive(message) {
      if (message?.connected !== true) {
        if (!connected) return;
        connected = false;
        raw = rest;
        blocked = { buttons: 0 };
        onLost();
        return;
      }
      const before = raw.buttons;
      connected = true;
      raw = parse(message);
      settle();
      if (isPaused()) {
        interrupt();
      } else if (isActive()) {
        onInput(toSnapshot({
          buttons: raw.buttons & ~blocked.buttons,
          left: blocked.left ? rest.left : raw.left,
          right: blocked.right ? rest.right : raw.right,
          lt: blocked.lt ? 0 : raw.lt,
          rt: blocked.rt ? 0 : raw.rt,
        }));
      } else if (raw.buttons & ~before) {
        onFirstPress();
      }
    },
  };
}

let noticeTimer = null;

/* The live region is always in the page, so a screen reader announces the change. */
export function showGamepadNotice(text) {
  const notice = document.getElementById('gamepadNotice');
  if (!notice) return;
  clearTimeout(noticeTimer);
  notice.textContent = text;
  noticeTimer = setTimeout(() => { notice.textContent = ''; }, NOTICE_MS);
}
