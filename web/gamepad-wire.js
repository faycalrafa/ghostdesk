/* Controller messages, little-endian. State values are in wire units:
 * buttons is a bit mask, sticks are int16 with positive y down, triggers 0..255. */
const CONNECT = 0x20;
const STATE = 0x21;
const DISCONNECT = 0x22;
const STICK_INTERVAL_MS = 8;
const RESEND_INTERVAL_MS = 100;
const NEUTRAL = Object.freeze({ buttons: 0, lx: 0, ly: 0, rx: 0, ry: 0, lt: 0, rt: 0 });
const FIELDS = Object.keys(NEUTRAL);

const clampInt = (value, min, max) => Math.max(min, Math.min(max, Math.round(value) || 0));
const normalize = (state) => ({
  buttons: (state?.buttons || 0) & 0x7fff,
  lx: clampInt(state?.lx, -32768, 32767),
  ly: clampInt(state?.ly, -32768, 32767),
  rx: clampInt(state?.rx, -32768, 32767),
  ry: clampInt(state?.ry, -32768, 32767),
  lt: clampInt(state?.lt, 0, 255),
  rt: clampInt(state?.rt, 0, 255),
});

export function encodeConnect(type) {
  return Uint8Array.of(CONNECT, type);
}

export function encodeState(seq, state) {
  const value = normalize(state);
  const bytes = new Uint8Array(17);
  const view = new DataView(bytes.buffer);
  view.setUint8(0, STATE);
  view.setUint32(1, seq >>> 0, true);
  view.setUint16(5, value.buttons, true);
  view.setInt16(7, value.lx, true);
  view.setInt16(9, value.ly, true);
  view.setInt16(11, value.rx, true);
  view.setInt16(13, value.ry, true);
  view.setUint8(15, value.lt);
  view.setUint8(16, value.rt);
  return bytes;
}

export function encodeDisconnect() {
  return Uint8Array.of(DISCONNECT);
}

/* Every message carries the full state and both channels share one sequence, so
 * a late unreliable message can never undo a newer one. The sequence continues
 * across connects, so a leftover from the last controller cannot block the next.
 * Use one sender per session. */
export function createGamepadSender({
  channel,
  mouseChannel,
  now = () => performance.now(),
  setTimer = (fn, ms) => setTimeout(fn, ms),
  clearTimer = (id) => clearTimeout(id),
}) {
  let connected = false;
  let state = NEUTRAL;
  let seq = 0;
  let lastStickSend = -Infinity;
  let stickTimer = null;
  let resendTimer = null;

  function send(target, bytes) {
    if (target?.readyState !== 'open') return;
    try {
      target.send(bytes);
    } catch {}
  }

  function cancelStick() {
    if (stickTimer !== null) clearTimer(stickTimer);
    stickTimer = null;
  }

  function cancelResend() {
    if (resendTimer !== null) clearTimer(resendTimer);
    resendTimer = null;
  }

  function sendState(target) {
    seq = (seq + 1) >>> 0 || 1;
    send(target, encodeState(seq, state));
  }

  function sendStick() {
    cancelStick();
    lastStickSend = now();
    sendState(mouseChannel?.readyState === 'open' ? mouseChannel : channel);
  }

  function resend() {
    cancelStick();
    sendState(channel);
    resendTimer = setTimer(resend, RESEND_INTERVAL_MS);
  }

  function update(input) {
    if (!connected) return;
    const next = normalize(input);
    const previous = state;
    if (FIELDS.every((field) => next[field] === previous[field])) return;
    state = next;
    const centred = (x, y) => !next[x] && !next[y] && Boolean(previous[x] || previous[y]);
    const reliable = next.buttons !== previous.buttons || next.lt !== previous.lt ||
      next.rt !== previous.rt || centred('lx', 'ly') || centred('rx', 'ry');
    if (reliable) {
      cancelStick();
      sendState(channel);
    } else if (stickTimer === null) {
      const wait = lastStickSend + STICK_INTERVAL_MS - now();
      if (wait > 0) stickTimer = setTimer(sendStick, wait);
      else sendStick();
    }
    if (FIELDS.every((field) => !next[field])) cancelResend();
    else if (resendTimer === null) resendTimer = setTimer(resend, RESEND_INTERVAL_MS);
  }

  function reset() {
    cancelStick();
    cancelResend();
    state = NEUTRAL;
    lastStickSend = -Infinity;
  }

  return {
    connect(type) {
      reset();
      connected = true;
      send(channel, encodeConnect(type));
    },
    update,
    disconnect() {
      reset();
      connected = false;
      send(channel, encodeDisconnect());
    },
    neutral() {
      update(NEUTRAL);
    },
  };
}
