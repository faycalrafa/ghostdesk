// The local hub API (icm/docs/nearby-services.md, C3). The cookie of the page goes with each request.

const BACKOFF_S = [1, 2, 4, 8];

const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

// Follows the state with one waiting request at a time. `onState` gets { state }, { error: 'offline' }
// while GhostDesk does not answer, or { error: 'forbidden' } once, after which nothing is asked again.
export async function hubState(onState) {
  let since = 0;
  let failures = 0;
  for (;;) {
    let state = null;
    try {
      const res = await fetch(`/api/hub/state?since=${since}`, { cache: 'no-store' });
      if (res.status === 403) {
        onState({ error: 'forbidden' });
        return;
      }
      if (res.ok) state = await res.json();
    } catch {
      state = null;
    }
    if (state) {
      failures = 0;
      since = state.version;
      onState({ state });
    } else {
      onState({ error: 'offline' });
      await sleep(BACKOFF_S[Math.min(failures++, BACKOFF_S.length - 1)] * 1000);
      since = 0; // a restarted GhostDesk counts from the start again
    }
  }
}

// Posts to /api/hub/<path>. Gives the answer, or throws with the sentence of the host, if any.
export async function hubPost(path, body) {
  const res = await fetch(`/api/hub/${path}`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  const answer = await res.json().catch(() => ({}));
  if (!res.ok) throw new Error(typeof answer.error === 'string' ? answer.error : '');
  return answer;
}
