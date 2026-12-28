// The control page: one visit to one link (contract R15).

import { RELAYS, STUN, PAGE_CODE, PHONE_CODE, Session, event, findKeys, hex, linkKey, open, parseLink, readEvent, seal }
  from './link.js';
import { openRelays } from './relay.js';
import { ACTION, actionPacket, bindKeys, bindPointer, createInput } from './input.js';

const HELLO_MS = 4000;
const SILENT_MS = 30_000; // no answer: the phone no longer has this link
const ASKED_MS = 90_000; // the phone itself says "timeout" after 60 s
const WAY_MS = 20_000;

const WORDS = {
  connecting: 'Connecting…',
  waiting: 'Waiting for a yes on the phone…',
  declined: 'Not allowed.',
  timeout: 'Not allowed.',
  busy: 'Somebody else is connected.',
  ended: 'This link no longer works. Ask for a new one.',
  noway: 'No direct way to this phone.',
  unsupported: 'This browser cannot do this.',
};

const byId = (id) => document.getElementById(id);
const [card, words, stage, screen, video, locked, field] =
  ['card', 'words', 'stage', 'screen', 'video', 'locked', 'keys'].map(byId);

const session = new Session();
const timers = {};
let relays = null;
let peer = null;
let channel = null;
let need = false; // the phone lets the page see, not touch
let send = async () => {};

const after = (name, ms, fn) => {
  clearTimeout(timers[name]);
  timers[name] = setTimeout(fn, ms);
};
const stop = (...names) => names.forEach((name) => clearTimeout(timers[name]));
const usable = () => session.state === 'live' && !need && locked.hidden && channel?.readyState === 'open';
const packet = (bytes) => { if (channel?.readyState === 'open') channel.send(bytes); };
const input = createInput({ send: packet });

function show() {
  const live = session.state === 'live';
  card.hidden = live;
  stage.hidden = !live;
  words.textContent = WORDS[session.state === 'ended' ? session.reason : session.state] ?? '';
}

function end(reason) {
  session.end(reason);
  finish();
}

function finish() {
  stop('hello', 'silent', 'asked', 'way');
  input.stop();
  field.blur();
  channel = null;
  peer?.close();
  peer = null;
  video.srcObject = null;
  if (document.fullscreenElement) document.exitFullscreen();
  if (relays) {
    const last = relays;
    relays = null;
    setTimeout(() => last.close(), 1000); // a "bye" is still on its way
  }
  show();
}

function live() {
  if (session.state === 'ended' || peer?.connectionState !== 'connected' || channel?.readyState !== 'open') return;
  stop('way', 'asked');
  session.live();
  show();
}

function fromChannel(data) {
  let m;
  try {
    m = JSON.parse(typeof data === 'string' ? data : new TextDecoder().decode(data));
  } catch {
    return;
  }
  if (m.t === 'locked') {
    locked.hidden = !m.on;
    if (m.on) input.stop();
  } else if (m.t === 'need' && m.what === 'accessibility') {
    need = true;
    input.stop();
    field.blur();
    for (const button of document.querySelectorAll('[data-touch]')) button.hidden = true;
  }
}

async function offered(sdp) {
  if (peer) return;
  const pc = new RTCPeerConnection({ iceServers: STUN.map((urls) => ({ urls })) });
  peer = pc;
  pc.ontrack = (e) => {
    video.srcObject = e.streams[0] ?? new MediaStream([e.track]);
    video.play().catch(() => {});
  };
  pc.ondatachannel = (e) => {
    if (e.channel.label !== 'control') return;
    channel = e.channel;
    channel.binaryType = 'arraybuffer';
    channel.onopen = live;
    channel.onmessage = (message) => fromChannel(message.data);
    channel.onclose = () => { if (peer === pc) end('ended'); };
    live();
  };
  pc.onicecandidate = (e) => {
    const c = e.candidate;
    if (c && c.candidate) send({ t: 'ice', c: c.candidate, mid: c.sdpMid, line: c.sdpMLineIndex });
  };
  pc.onconnectionstatechange = () => {
    if (pc.connectionState === 'connected') live();
    else if (pc.connectionState === 'failed') end('noway');
  };
  after('way', WAY_MS, () => end('noway'));
  await pc.setRemoteDescription({ type: 'offer', sdp });
  await pc.setLocalDescription(await pc.createAnswer());
  await send({ t: 'sdp', type: 'answer', sdp: pc.localDescription.sdp });
}

const early = []; // candidates that came before the offer
const candidate = (m) => peer.addIceCandidate({ candidate: m.c, sdpMid: m.mid, sdpMLineIndex: m.line }).catch(() => {});

async function fromPhone(m) {
  stop('hello', 'silent');
  if (session.state === 'ended') return finish();
  show();
  if (m.t === 'wait' && !peer) after('asked', ASKED_MS, () => end('ended'));
  if (m.t === 'ice') {
    if (peer?.remoteDescription) await candidate(m);
    else early.push(m);
  } else if (m.t === 'sdp' && m.type === 'offer') {
    stop('asked');
    await offered(m.sdp);
    for (const one of early.splice(0)) await candidate(one);
  }
}

function browserName() {
  const agent = navigator.userAgent;
  const pick = (list) => list.find(([mark]) => agent.includes(mark))?.[1];
  const browser = pick([['Firefox', 'Firefox'], ['Edg', 'Edge'], ['OPR', 'Opera'], ['Chrome', 'Chrome'], ['Safari', 'Safari']]);
  const system = pick([['Android', 'Android'], ['iPhone', 'iPhone'], ['iPad', 'iPad'], ['Windows', 'Windows'],
    ['Mac', 'macOS'], ['Linux', 'Linux']]);
  return [browser ?? 'A browser', system].filter(Boolean).join(' on ').slice(0, 40);
}

async function start(secret) {
  const [phone, own] = [await findKeys(secret, PHONE_CODE), await findKeys(secret, PAGE_CODE)];
  const key = await linkKey(phone.f);
  let queue = Promise.resolve();
  let greeting = false;
  send = async (message) => {
    const to = relays;
    const sealed = await seal(key, JSON.stringify(session.wrap(message)), 'page');
    to?.publish(await event(phone.publicKey, sealed));
  };
  const hello = () => {
    send({ t: 'hello', name: browserName() });
    after('hello', HELLO_MS, hello);
  };
  relays = openRelays({
    urls: RELAYS,
    own: hex(own.publicKey),
    read: (e) => readEvent(e, own.publicKey),
    deliver: (content) => {
      queue = queue.then(async () => {
        const m = session.take(await open(key, content, 'phone'));
        if (m) await fromPhone(m);
      }).catch(() => end('noway'));
    },
    opened: () => {
      if (greeting || session.state !== 'connecting') return;
      greeting = true;
      after('silent', SILENT_MS, () => end('ended'));
      hello();
    },
  });
  after('silent', SILENT_MS, () => end('noway')); // no relay at all
}

function leave() {
  if (session.state === 'ended') return;
  send({ t: 'bye' });
  end('ended');
}

function bind() {
  bindPointer(screen, video, input, usable);
  bindKeys(screen, field, packet, usable);
  for (const button of document.querySelectorAll('#bar button')) {
    button.addEventListener('pointerdown', (e) => e.preventDefault()); // the keyboard stays open
  }
  for (const [id, code] of [['back', ACTION.back], ['home', ACTION.home], ['recents', ACTION.recents]]) {
    byId(id).addEventListener('click', () => {
      if (!usable()) return;
      packet(actionPacket(code, true));
      packet(actionPacket(code, false));
    });
  }
  byId('keyboard').addEventListener('click', () => {
    if (document.activeElement === field) field.blur();
    else field.focus();
  });
  const full = byId('full');
  full.hidden = !stage.requestFullscreen;
  full.addEventListener('click', () => {
    if (document.fullscreenElement) document.exitFullscreen();
    else stage.requestFullscreen().catch(() => {});
  });
  byId('end').addEventListener('click', leave);
  window.addEventListener('pagehide', leave);
}

// Read once, then out of the address bar and the history.
const secret = parseLink(location.hash);
history.replaceState(null, '', location.pathname + location.search);
show();
if (!window.RTCPeerConnection || !window.WebSocket || !window.crypto?.subtle || !window.BigInt) end('unsupported');
else if (!secret) end('ended');
else {
  bind();
  start(secret).catch(() => end('unsupported'));
}
