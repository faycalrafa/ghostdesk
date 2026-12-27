// Packets of the service "remote" (icm/docs/nearby-services.md, C5) and the queue that sends them
// through the local hub API. A packet here is its kind byte and then the payload. No DOM.

export const KIND = Object.freeze({ action: 0x10, move: 0x11, button: 0x12, scroll: 0x13, text: 0x14, key: 0x15, point: 0x16 });
export const ACTION = Object.freeze({
  up: 1, down: 2, left: 3, right: 4, ok: 5, back: 6, home: 7, menu: 8, volumeUp: 9, volumeDown: 10,
  mute: 11, playPause: 12, next: 13, previous: 14,
});
export const BATCH_MS = 16;
export const BATCH_MAX = 64;
export const REPEAT_MS = 250;
const TEXT_MAX = 1024;
const QUEUE_MAX = 512;
const DOM_CODE = /^[!-~]{1,24}$/;

const clamp16 = (value) => Math.max(-32768, Math.min(32767, Math.round(value) || 0));
const flag = (down) => (down ? 1 : 0);

function vector(kind, dx, dy) {
  const packet = new Uint8Array(5);
  const view = new DataView(packet.buffer);
  view.setUint8(0, kind);
  view.setInt16(1, clamp16(dx));
  view.setInt16(3, clamp16(dy));
  return packet;
}

export const action = (code, down) => Uint8Array.of(KIND.action, code, flag(down));
export const move = (dx, dy) => vector(KIND.move, dx, dy);
export const button = (index, down) => Uint8Array.of(KIND.button, index, flag(down));
export const scroll = (dx, dy) => vector(KIND.scroll, dx, dy);
// A place on the shared picture, x and y as parts of 65535; phase 0 move, 1 down, 2 up.
export function pointPacket(phase, x, y) {
  const packet = Uint8Array.of(KIND.point, phase, 0, 0, 0, 0);
  const view = new DataView(packet.buffer);
  const part = (value) => Math.max(0, Math.min(65535, Math.round(value) || 0));
  view.setUint16(2, part(x));
  view.setUint16(4, part(y));
  return packet;
}
// The whole gamepad message of the viewer, so its first byte is there twice.
export const pad = (message) => Uint8Array.of(message[0], ...message);

// Gives null for a code that the packet cannot carry.
export function key(down, mods, code) {
  if (!DOM_CODE.test(code)) return null;
  return Uint8Array.of(KIND.key, flag(down), mods & 15, ...[...code].map((c) => c.charCodeAt(0)));
}

// One packet for each 1 024 bytes, cut between characters.
export function text(value) {
  const encoder = new TextEncoder();
  const packets = [];
  let bytes = [];
  const end = () => {
    if (bytes.length) packets.push(Uint8Array.of(KIND.text, ...bytes));
    bytes = [];
  };
  for (const char of String(value).replaceAll('\0', '')) {
    const next = encoder.encode(char);
    if (bytes.length + next.length > TEXT_MAX) end();
    bytes.push(...next);
  }
  end();
  return packets;
}

export function base64(bytes) {
  return btoa(String.fromCharCode(...bytes));
}

// The last packet of the queue and the new one as one packet, or null if both have to go.
function joined(last, packet) {
  if (!last || last[0] !== packet[0] || (packet[0] !== KIND.move && packet[0] !== KIND.scroll)) return null;
  const a = new DataView(last.buffer);
  const b = new DataView(packet.buffer);
  const dx = a.getInt16(1) + b.getInt16(1);
  const dy = a.getInt16(3) + b.getInt16(3);
  return dx === clamp16(dx) && dy === clamp16(dy) ? vector(packet[0], dx, dy) : null;
}

// Collects packets for 16 ms and never has more than one request on its way. What is held is
// repeated every 250 ms, because the other device releases it after 1 s of silence.
export function createRemoteSender({
  post,
  onError = () => {},
  setTimer = (fn, ms) => setTimeout(fn, ms),
  clearTimer = (id) => clearTimeout(id),
}) {
  const held = new Map(); // name -> { down, up }
  let target = '';
  let generation = 0;
  let queue = [];
  let batchTimer = null;
  let repeatTimer = null;
  let busy = false;

  function schedule() {
    if (batchTimer === null && !busy && queue.length) batchTimer = setTimer(flush, BATCH_MS);
  }

  function push(packet) {
    if (!target || !packet) return;
    const one = joined(queue.at(-1), packet);
    if (one) queue[queue.length - 1] = one;
    else queue.push(packet);
    if (queue.length > QUEUE_MAX) queue = []; // the other side releases what is held by itself
    schedule();
  }

  async function flush() {
    batchTimer = null;
    if (busy || !queue.length) return;
    const sent = generation;
    busy = true;
    try {
      await post('remote/events', { id: target, packets: queue.splice(0, BATCH_MAX).map(base64) });
    } catch (error) {
      if (sent === generation) { // old input is never sent later
        queue = [];
        onError(error);
      }
    }
    busy = false;
    schedule();
  }

  function repeat() {
    repeatTimer = null;
    if (!held.size) return;
    for (const { down } of held.values()) push(down);
    repeatTimer = setTimer(repeat, REPEAT_MS);
  }

  function release(name) {
    const entry = held.get(name);
    if (!entry) return;
    held.delete(name);
    push(entry.up);
  }

  return {
    push,
    release,
    hold(name, down, up) {
      if (!target || !down || held.has(name)) return;
      held.set(name, { down, up });
      push(down);
      if (repeatTimer === null) repeatTimer = setTimer(repeat, REPEAT_MS);
    },
    releaseAll() {
      for (const name of [...held.keys()]) release(name);
    },
    target: () => target,
    start(id) {
      if (id === target) return;
      this.stop();
      target = id;
    },
    // Forgets what waits: "close" releases everything on the other side.
    stop() {
      generation += 1;
      target = '';
      queue = [];
      held.clear();
      if (batchTimer !== null) clearTimer(batchTimer);
      if (repeatTimer !== null) clearTimer(repeatTimer);
      batchTimer = null;
      repeatTimer = null;
    },
  };
}
