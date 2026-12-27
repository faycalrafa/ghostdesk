// What the walkie-talkie page shows, and the talk key, as pure functions: no DOM, no network.

export const TALK_S = 60; // the host ends a longer talk
export const SCAN_MS = 10_000; // the host stops looking 30 s after the last time the page asked

// `walkie` is state.services.walkie; `holding` says whether the key is down here.
// view: off, lobby, joining or channel. key: ready, asking, air, receiving, busy or wait.
export function radioState(walkie, holding = false) {
  if (!walkie) return { view: 'off' }; // the switch only says whether to tell about new channels
  const channel = walkie.channel;
  const note = walkie.note || '';
  if (!channel) return { view: 'lobby', note };
  if (channel.joining) return { view: 'joining', note };
  const members = channel.members ?? [];
  const me = members.find((member) => member.you)?.n;
  const other = Boolean(channel.floor) && channel.floor !== me;
  let key = 'ready';
  if (channel.talking) key = 'air';
  else if (other) key = holding ? 'busy' : 'receiving';
  else if (holding) key = note === 'busy' || note === 'wait' ? note : 'asking';
  return {
    view: 'channel',
    key,
    note,
    members,
    speaker: other ? members.find((member) => member.n === channel.floor)?.callsign ?? '' : '',
    callsign: members.find((member) => member.you)?.callsign ?? walkie.callsign,
    level: Math.min(100, Math.max(0, Number(channel.level) || 0)),
  };
}

export function timeLeft(since, now) {
  return Math.max(0, TALK_S - Math.floor((now - since) / 1000));
}

// The key is down while any of its sources (pointer, Space, a click of a screen reader) is.
// `send(on)` is called once per change, and only after the one before has finished, so that a short
// press never reaches the host as release before press.
export function holdToTalk(send) {
  const sources = new Set();
  let chain = Promise.resolve();
  const tell = (on) => {
    chain = chain.then(() => send(on)).catch(() => {});
    return chain;
  };
  return {
    get held() {
      return sources.size > 0;
    },
    has: (source) => sources.has(source),
    press(source) {
      const idle = sources.size === 0;
      sources.add(source);
      return idle ? tell(true) : chain;
    },
    release(source) {
      return sources.delete(source) && sources.size === 0 ? tell(false) : chain;
    },
    releaseAll() {
      if (sources.size === 0) return chain;
      sources.clear();
      return tell(false);
    },
  };
}
