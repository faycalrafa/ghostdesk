// The control link (contract R15): the link, its keys, sealed messages, Nostr events and one visit. No DOM.

import { schnorr, utils } from './vendor/secp256k1.js';

export const RELAYS = Object.freeze(['wss://relay.damus.io', 'wss://nos.lol', 'wss://relay.primal.net', 'wss://nostr.mom']);
export const STUN = Object.freeze(['stun:stun.cloudflare.com:3478', 'stun:stun.l.google.com:19302']);
export const EVENT_KIND = 20445;
export const MAX_AGE_S = 90;
export const PHONE_CODE = '0000000000000001';
export const PAGE_CODE = '0000000000000002';
const IV_LEN = 12;
const CONTENT_MAX = 96 * 1024;

const encoder = new TextEncoder();
const bytesOf = (text) => encoder.encode(text);
export const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
export const unhex = (text) => Uint8Array.from({ length: text.length / 2 }, (_, i) => parseInt(text.slice(2 * i, 2 * i + 2), 16));
const random = (n) => crypto.getRandomValues(new Uint8Array(n));
const sha256 = async (bytes) => new Uint8Array(await crypto.subtle.digest('SHA-256', bytes));

function toBase64(bytes) {
  let text = '';
  for (const b of bytes) text += String.fromCharCode(b);
  return btoa(text);
}

const fromBase64 = (text) => Uint8Array.from(atob(text), (c) => c.charCodeAt(0));

/** The 64 digits S of "#1…", or null for anything else, such as a link that was cut. */
export function parseLink(hash) {
  const match = /^#1([0-9a-f]{64})$/.exec(String(hash));
  return match ? match[1] : null;
}

async function hmac(key, label) {
  const imported = await crypto.subtle.importKey('raw', key, { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
  return new Uint8Array(await crypto.subtle.sign('HMAC', imported, bytesOf(label)));
}

/** The find secret and the Nostr key pair of R6, as lo_find_keys makes them. */
export async function findKeys(user, code) {
  const f = await sha256(bytesOf(`lightsout-find-v1\n${user}\n${code}`));
  for (let i = 0; i < 10; i += 1) {
    const secret = await hmac(f, i ? `nostr${i}` : 'nostr');
    if (utils.isValidPrivateKey(secret)) return { f, secret, publicKey: schnorr.getPublicKey(secret) };
  }
  throw new Error('no key');
}

/** E, the key of the messages, from the phone's find secret. */
export const linkKey = (f) => hmac(f, 'link');

const aes = (key, use) => crypto.subtle.importKey('raw', key, 'AES-GCM', false, [use]);
const params = (iv, from) => ({ name: 'AES-GCM', iv, additionalData: bytesOf(from) });

/** [12 random][ciphertext and tag]; from is 'phone' or 'page', who sends. */
export async function seal(key, text, from, iv = random(IV_LEN)) {
  const sealed = await crypto.subtle.encrypt(params(iv, from), await aes(key, 'encrypt'), bytesOf(text));
  const out = new Uint8Array(IV_LEN + sealed.byteLength);
  out.set(iv);
  out.set(new Uint8Array(sealed), IV_LEN);
  return out;
}

/** The text, or null when the key, the sender or a byte is wrong. */
export async function open(key, sealed, from) {
  if (sealed.length <= IV_LEN + 16) return null;
  try {
    const plain = await crypto.subtle.decrypt(
      params(sealed.subarray(0, IV_LEN), from), await aes(key, 'decrypt'), sealed.subarray(IV_LEN));
    return new TextDecoder('utf-8', { fatal: true }).decode(plain);
  } catch {
    return null;
  }
}

const eventId = (e) => sha256(bytesOf(JSON.stringify([0, e.pubkey, e.created_at, e.kind, e.tags, e.content])));

/** A NIP-01 event for the x-only key `to`, signed with a fresh key. */
export async function event(to, content, now = Date.now() / 1000) {
  const secret = utils.randomPrivateKey();
  const made = {
    pubkey: hex(schnorr.getPublicKey(secret)),
    created_at: Math.floor(now),
    kind: EVENT_KIND,
    tags: [['p', hex(to)]],
    content: toBase64(content),
  };
  const id = await eventId(made);
  return { id: hex(id), ...made, sig: hex(await schnorr.sign(id, secret, random(32))) };
}

/** The content of an event for `own`, or null when it is not one or its id or signature is wrong. */
export async function readEvent(e, own) {
  const is64 = (v) => typeof v === 'string' && /^[0-9a-f]{64}$/.test(v);
  if (!e || e.kind !== EVENT_KIND || !is64(e.id) || !is64(e.pubkey) || !/^[0-9a-f]{128}$/.test(e.sig)) return null;
  if (!Number.isInteger(e.created_at) || typeof e.content !== 'string' || e.content.length > CONTENT_MAX) return null;
  if (!Array.isArray(e.tags) || !e.tags.some((t) => Array.isArray(t) && t[0] === 'p' && t[1] === hex(own))) return null;
  try {
    const id = await eventId(e);
    if (hex(id) !== e.id || !(await schnorr.verify(unhex(e.sig), id, unhex(e.pubkey)))) return null;
    return fromBase64(e.content);
  } catch {
    return null;
  }
}

/** One visit of the page: its `s`, the numbers of the messages and where it stands. */
export class Session {
  constructor({ id = hex(random(8)), now = () => Date.now() / 1000 } = {}) {
    this.id = id;
    this.now = now;
    this.state = 'connecting'; // then 'waiting', 'live', 'ended'
    this.reason = '';
    this.sent = 0;
    this.seen = new Set();
  }

  wrap(message) {
    this.sent += 1;
    return { ...message, s: this.id, n: this.sent, at: Math.floor(this.now()) };
  }

  /** A message of the phone for this visit, each `n` once and none older than 90 s; else null. */
  take(text) {
    if (this.state === 'ended' || text === null) return null;
    let m;
    try {
      m = JSON.parse(text);
    } catch {
      return null;
    }
    if (!m || m.s !== this.id || !Number.isInteger(m.n) || m.n < 1 || this.seen.has(m.n)) return null;
    if (!Number.isFinite(m.at) || this.now() - m.at > MAX_AGE_S) return null;
    this.seen.add(m.n);
    if ((m.t === 'wait' || m.t === 'sdp') && this.state === 'connecting') this.state = 'waiting';
    else if (m.t === 'no') this.end(['declined', 'busy', 'ended', 'timeout'].includes(m.why) ? m.why : 'ended');
    else if (m.t === 'bye') this.end('ended');
    return m;
  }

  live() {
    if (this.state !== 'ended') this.state = 'live';
  }

  end(reason) {
    if (this.state === 'ended') return false;
    this.state = 'ended';
    this.reason = reason;
    return true;
  }
}
