import { useEffect, useRef } from 'react';

import { setGhost } from '../web.ts';
import type { Mood } from '../web.ts';

/** The mascot. Its drawing is made by web/ghost.js and holds no text of anybody. */
export function Ghost({ mood, small = false }: { mood: Mood; small?: boolean }) {
  const place = useRef<HTMLSpanElement>(null);
  useEffect(() => setGhost(place.current, mood), [mood]);
  return <span ref={place} className={small ? 'gdGhost ghostSmall' : 'gdGhost'} aria-hidden="true" />;
}
