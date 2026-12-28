// The relays of the control link: one WebSocket each, a subscription for our key, each event once. No DOM.

import { EVENT_KIND, MAX_AGE_S } from './link.js';

const AGAIN_MS = [2000, 4000, 8000];
const MESSAGE_MAX = 128 * 1024;

/**
 * `own` is our x-only key in hex. `read` checks an event and gives its content or null; `deliver` gets the content
 * of each event once, however many relays have it. `opened` is called for each connection.
 */
export function openRelays({
  urls, own, read, deliver, opened = () => {},
  Socket = globalThis.WebSocket,
  setTimer = (fn, ms) => setTimeout(fn, ms),
  clearTimer = (id) => clearTimeout(id),
  now = () => Date.now() / 1000,
}) {
  const seen = new Set();
  const links = urls.map((url) => ({ url, socket: null, timer: null, tries: 0 }));
  let closed = false;

  async function take(text) {
    if (typeof text !== 'string' || text.length > MESSAGE_MAX) return;
    let message;
    try {
      message = JSON.parse(text);
    } catch {
      return;
    }
    const event = Array.isArray(message) && message[0] === 'EVENT' ? message[2] : null;
    if (!event || seen.has(event.id)) return;
    const content = await read(event);
    // Only a checked event is remembered, so a forged copy cannot hide the real one.
    if (content === null || closed || seen.has(event.id)) return;
    seen.add(event.id);
    deliver(content);
  }

  function again(link) {
    if (closed || link.timer !== null) return;
    const wait = AGAIN_MS[Math.min(link.tries, AGAIN_MS.length - 1)];
    link.tries += 1;
    link.timer = setTimer(() => {
      link.timer = null;
      connect(link);
    }, wait);
  }

  function connect(link) {
    let socket;
    try {
      socket = new Socket(link.url);
    } catch {
      again(link);
      return;
    }
    link.socket = socket;
    socket.onopen = () => {
      link.tries = 0;
      const filter = { kinds: [EVENT_KIND], '#p': [own], since: Math.floor(now()) - MAX_AGE_S };
      socket.send(JSON.stringify(['REQ', 'link', filter]));
      opened();
    };
    socket.onmessage = (e) => { take(e.data); };
    socket.onclose = () => {
      link.socket = null;
      again(link);
    };
    socket.onerror = () => {}; // a close follows
  }

  links.forEach(connect);

  return {
    publish(event) {
      const text = JSON.stringify(['EVENT', event]);
      for (const { socket } of links) if (socket && socket.readyState === 1) socket.send(text);
    },
    close() {
      closed = true;
      for (const link of links) {
        if (link.timer !== null) clearTimer(link.timer);
        link.timer = null;
        link.socket?.close();
      }
    },
  };
}
