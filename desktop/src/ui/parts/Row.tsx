import type { ReactNode } from 'react';

import { Icon } from './Icon.tsx';
import type { IconName } from './Icon.tsx';

export type Presence = 'on' | 'off' | 'busy' | undefined;

export function Tile({ icon, presence, large = false }: { icon: IconName; presence?: Presence; large?: boolean }) {
  return (
    <span className={large ? 'tile tileLarge' : 'tile'}>
      <Icon name={icon} size={large ? 26 : 20} />
      {presence && <span className={`presence ${presence}`} />}
    </span>
  );
}

interface RowProps {
  icon?: IconName;
  /** Stands where the picture of a device would. */
  lead?: ReactNode;
  presence?: Presence;
  title: string;
  text?: ReactNode;
  end?: ReactNode;
  current?: boolean;
  dim?: boolean;
  disabled?: boolean;
  onClick?: (() => void) | undefined;
}

/** A line of a list: a button when it does something, else plain. */
export function Row({ icon, lead, presence, title, text, end, current = false, dim = false, disabled = false, onClick }: RowProps) {
  const inside = (
    <>
      {lead ?? (icon && <Tile icon={icon} presence={presence} />)}
      <span className="rowWords">
        <span className="rowTitle" dir="auto">{title}</span>
        {text && <span className="rowText">{text}</span>}
      </span>
    </>
  );
  const className = `row${current ? ' current' : ''}${dim ? ' dim' : ''}`;
  if (!onClick) return <div className={className}>{inside}{end && <span className="rowEnd">{end}</span>}</div>;
  return (
    <button type="button" className={className} aria-current={current || undefined} disabled={disabled} onClick={onClick}>
      {inside}
      {end && <span className="rowEnd">{end}</span>}
    </button>
  );
}

export function Badge({ count, label }: { count: number; label: string }) {
  if (count <= 0) return null;
  return <span className="badge" aria-label={label}>{count > 99 ? '99+' : count}</span>;
}

/** A titled group of lines. */
export function Card({ title, note, children }: { title?: string; note?: ReactNode; children: ReactNode }) {
  return (
    <section className="group">
      {title && <h2 className="groupTitle">{title}</h2>}
      <div className="card">{children}</div>
      {note && <p className="groupNote">{note}</p>}
    </section>
  );
}
