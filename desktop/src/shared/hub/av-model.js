// Pure model helpers for "Sound & camera" (extracted from retired web/hub/av.js).

const MODES = ['speaker', 'mic', 'camera'];

// Which choices are shown for a device, and why the others are not. A computer never lends its
// microphone or camera. What is already in use stays shown, so that it can be stopped.
export function avChoices(device, sessions = []) {
  const used = sessions.filter((s) => s.id === device?.id && s.state !== 'closed').map((s) => s.mode);
  let offered = MODES;
  let reason = '';
  if (device?.relation !== 'own' && device?.relation !== 'friend') [offered, reason] = [[], 'hub.av.pairFirst'];
  else if (!device.online) [offered, reason] = [[], 'hub.av.offline'];
  else if (device.type !== 'phone') [offered, reason] = [['speaker'], 'hub.av.computerOnly'];
  return { modes: MODES.filter((m) => offered.includes(m) || used.includes(m)), reason };
}

// The session a card is about: the live one, else one that ended with a reason not yet put away.
export function avSession(sessions, id, mode, seen = new Set()) {
  const mine = (sessions ?? []).filter((s) => s.id === id && s.mode === mode);
  return mine.find((s) => s.state !== 'closed')
    ?? mine.find((s) => s.why && !seen.has(s.channel)) ?? null;
}
