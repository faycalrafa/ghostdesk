import { useEffect, useRef, useState } from 'react';

import type { Cast } from '../../shared/api.ts';
import { castState } from '../web.ts';

/** Where the cast is now: the host says it only when something changes, and time goes on in between. */
export function useClock(cast: Cast | undefined): number {
  const { playing, pos, dur } = castState(cast);
  const at = useRef(0);
  const last = useRef<Cast | undefined>(undefined);
  const [, tick] = useState(0);
  if (last.current !== cast) {
    last.current = cast;
    at.current = performance.now();
  }
  useEffect(() => {
    if (!playing) return undefined;
    const timer = setInterval(() => tick((n) => n + 1), 500);
    return () => clearInterval(timer);
  }, [playing]);
  const now = pos + (playing ? performance.now() - at.current : 0);
  return Math.round(dur > 0 ? Math.min(now, dur) : now);
}
