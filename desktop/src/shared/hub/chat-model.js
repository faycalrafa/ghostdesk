// What the chat page shows, as pure functions: no DOM, no network.

import { formatSize } from './folders-model.js';

export { timeText as lengthText } from './cast-model.js'; // of a voice message, in ms: m:ss

export const TEXT_MAX = 4000; // code points, as the host counts them
export const COUNT_FROM = 3800;

// An address ends at a space, a quote or angle bracket, or a character that hides or reorders text.
const ADDRESS = /https?:\/\/[^\s<>"'`\p{Cc}\u061C\u200B-\u200F\u2028-\u202E\u2060-\u2069\uFEFF]+/giu;
const PAIRS = { ')': '(', ']': '[', '}': '{' };

const dayOf = (at) => {
  const date = new Date(at);
  return `${date.getFullYear()}-${date.getMonth() + 1}-${date.getDate()}`;
};

// The messages in the order given, cut where the local day changes.
export function groupByDay(messages) {
  const groups = [];
  for (const message of messages ?? []) {
    const day = dayOf(message.at);
    if (groups.at(-1)?.day !== day) groups.push({ day, at: message.at, messages: [] });
    groups.at(-1).messages.push(message);
  }
  return groups;
}

// The punctuation of the sentence around an address is not part of it.
function trimmed(address) {
  let end = address.length;
  for (; end > 0; --end) {
    const last = address[end - 1];
    const open = PAIRS[last];
    if (open) {
      const head = address.slice(0, end);
      if (head.split(last).length <= head.split(open).length) break;
    } else if (!'.,;:!?'.includes(last)) break;
  }
  return address.slice(0, end);
}

// The text as parts: { text } and, for http and https addresses, { text, href }.
export function linkParts(text) {
  const source = String(text ?? '');
  const parts = [];
  let done = 0;
  for (const match of source.matchAll(ADDRESS)) {
    const address = trimmed(match[0]);
    if (!URL.canParse(address)) continue;
    if (match.index > done) parts.push({ text: source.slice(done, match.index) });
    parts.push({ text: address, href: address });
    done = match.index + address.length;
  }
  if (done < source.length) parts.push({ text: source.slice(done) });
  return parts;
}

export function unreadTotal(threads) {
  return (threads ?? []).reduce((sum, thread) => sum + (thread.blocked ? 0 : thread.unread || 0), 0);
}

// The devices, and as absent strangers those that only a thread still knows: their history can be
// read and they can be unblocked.
export function withThreads(devices, threads) {
  const known = new Set((devices ?? []).map((device) => device.id));
  return [...(devices ?? []), ...(threads ?? []).filter((thread) => !known.has(thread.id))
    .map((thread) => ({ id: thread.id, name: thread.name, relation: 'stranger', online: false }))];
}

// The tick of an own message: 'waiting', 'held' (an own computer has it), 'delivered' or 'seen';
// '' for a received one.
export function tickOf(message) {
  if (!message?.out) return '';
  if (message.state === 'delivered' || message.state === 'seen') return message.state;
  return message.held ? 'held' : 'waiting';
}

const EMOJI = /^(\p{Extended_Pictographic}|\p{Regional_Indicator}{2})/u;

// One to three emoji and nothing else: such a message is shown large.
export function onlyEmoji(text) {
  const source = String(text ?? '');
  if (!source || source.length > 64) return false; // longer than three of the longest
  const parts = [...new Intl.Segmenter().segment(source)];
  return parts.length <= 3 && parts.every(({ segment }) => EMOJI.test(segment));
}

export function sizeText(bytes, language) {
  return formatSize(bytes, language);
}
