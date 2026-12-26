// Stream health rules: how much to buffer, and what makes a picture weak. Pure, no imports.

// Picture buffer for the next probe: a base by ping, plus extra room while frames are dropped.
export function nextBuffer({ rttMs, droppedDelta, extra = 0 }) {
  if (!Number.isFinite(rttMs)) return { targetMs: null, extra };
  const base = rttMs >= 80 ? 50 : rttMs >= 20 ? 30 : 20;
  if (droppedDelta >= 3) extra = Math.min(extra + 15, 45);
  else if (droppedDelta === 0) extra = Math.max(extra - 5, 0);
  return { targetMs: base + extra, extra };
}

// Triggers once, after `requiredStreak` congested samples in a row with the same cause:
// 'network' for loss or ping, 'device' when only dropped frames speak.
export function createWeakNetworkDetector({ warmupTicks = 5, requiredStreak = 4 } = {}) {
  let ticks = 0;
  let streak = 0;
  let streakCause = null;
  let triggered = false;
  const calm = () => {
    streak = 0;
    streakCause = null;
    return { trigger: false, congested: false, streak: 0, cause: null };
  };
  return {
    reset() {
      ticks = 0;
      streak = 0;
      streakCause = null;
      triggered = false;
    },
    sample({ rttMs = null, lossPct = 0, pktsDelta = 0, framesDroppedDelta = 0, canTrigger = true } = {}) {
      if (triggered) return { trigger: false, congested: false, streak, cause: null };
      ticks++;
      if (ticks <= warmupTicks) return calm();
      const pkts = Number.isFinite(pktsDelta) ? pktsDelta : 0;
      const loss = Number.isFinite(lossPct) ? lossPct : 0;
      const rtt = Number.isFinite(rttMs) ? rttMs : null;
      const dropped = Number.isFinite(framesDroppedDelta) ? framesDroppedDelta : 0;
      const network = (pkts >= 20 && loss >= 5) || (rtt !== null && rtt >= 220 && pkts >= 10);
      const cause = network ? 'network' : dropped >= 5 && pkts >= 10 ? 'device' : null;
      if (!cause) return calm();
      streak = cause === streakCause ? streak + 1 : 1;
      streakCause = cause;
      if (streak >= requiredStreak && canTrigger) {
        triggered = true;
        return { trigger: true, congested: true, streak, cause };
      }
      return { trigger: false, congested: true, streak, cause };
    },
  };
}
