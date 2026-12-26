import type { ReactNode } from 'react';

import type { Mood } from '../web.ts';
import { Ghost } from './Ghost.tsx';

interface EmptyProps { mood: Mood; title: string; text?: string | undefined; small?: boolean; children?: ReactNode }

/** A place without content: the ghost, what is the case, and what to do about it. */
export function Empty({ mood, title, text, small = false, children }: EmptyProps) {
  return (
    <div className={small ? 'empty emptySmall' : 'empty'}>
      <Ghost mood={mood} small={small} />
      <p className="emptyTitle">{title}</p>
      {text && <p className="emptyText">{text}</p>}
      {children && <div className="emptyActions">{children}</div>}
    </div>
  );
}
