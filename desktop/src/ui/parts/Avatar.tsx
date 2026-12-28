import { useState } from 'react';

import { useFace } from './Face.ts';
import type { Presence } from './Row.tsx';

/** The first sign of a name, as one grapheme: an emoji or a letter with its marks stays whole. */
export function initial(name: string): string {
  const [first] = new Intl.Segmenter().segment(name.trim());
  return first?.segment.toLocaleUpperCase() ?? '';
}

/** A person in a chat. The name stands beside it, so neither picture nor letter says anything of its own. */
export function Avatar({ name, presence, person, face }: { name: string; presence?: Presence; person?: string; face?: string }) {
  const url = useFace(person, face);
  const [broken, setBroken] = useState('');
  return (
    <span className="avatar">
      {url && url !== broken ? <img src={url} alt="" onError={() => setBroken(url)} /> : <span aria-hidden="true">{initial(name)}</span>}
      {presence && <span className={`presence ${presence}`} />}
    </span>
  );
}
