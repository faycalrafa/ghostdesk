// What the Cast tab and the cast bar show, from the host's cast service. No DOM, no imports.

const WHY = ['drm', 'format', 'off', 'full', 'slow', 'unpaired', 'permission', 'unavailable', 'invalid',
  'connection', 'refused', 'left'];

export function castState(service) {
  return {
    phase: service?.phase ?? 'idle',
    title: service?.title ?? '',
    playing: Boolean(service?.playing),
    pos: service?.pos ?? 0,
    dur: service?.dur ?? 0,
    live: Boolean(service?.live),
    receivers: service?.receivers ?? [],
    here: service?.playing_here ?? [],
  };
}

export function timeText(ms) {
  const all = Number.isFinite(ms) && ms > 0 ? Math.floor(ms / 1000) : 0;
  const hours = Math.floor(all / 3600);
  const minutes = Math.floor(all / 60) % 60;
  const two = (n) => String(n).padStart(2, '0');
  const seconds = two(all % 60);
  return hours ? `${hours}:${two(minutes)}:${seconds}` : `${minutes}:${seconds}`;
}

// The devices that can be cast to, in the order the host gives them.
export function castChoices(devices) {
  return (devices ?? []).filter((d) => d.online && (d.relation === 'own' || d.relation === 'friend'));
}

export function castWhyKey(why) {
  return WHY.includes(why) ? `hub.cast.why.${why}` : '';
}
