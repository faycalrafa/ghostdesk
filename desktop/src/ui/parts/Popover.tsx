import { useEffect, useRef } from 'react';
import type { KeyboardEvent, ReactNode } from 'react';

interface PopoverProps {
  label: string; onClose: () => void; children: ReactNode; className?: string; role?: 'menu' | 'dialog';
  /** How many choices stand in one row, for the arrow keys. */
  columns?: number;
}

/** The box of a menu for other choices. It stands in a `.menuPlace`; a click beside it and Escape close it. */
export function Popover({ label, onClose, children, className = '', role = 'menu', columns = 1 }: PopoverProps) {
  const box = useRef<HTMLDivElement>(null);
  const before = useRef<HTMLElement | null>(null);
  const close = useRef(onClose);
  close.current = onClose;
  useEffect(() => {
    before.current = document.activeElement as HTMLElement | null;
    box.current?.querySelector<HTMLElement>('button')?.focus({ preventScroll: true });
    const beside = (event: PointerEvent) => {
      if (!box.current?.parentElement?.contains(event.target as Node)) close.current();
    };
    window.addEventListener('pointerdown', beside, true);
    return () => window.removeEventListener('pointerdown', beside, true);
  }, []);
  function keys(event: KeyboardEvent) {
    const all = [...box.current!.querySelectorAll<HTMLElement>('button')];
    const at = all.indexOf(document.activeElement as HTMLElement);
    const step = { ArrowRight: 1, ArrowLeft: -1, ArrowDown: columns, ArrowUp: -columns }[event.key];
    if (step !== undefined) all[(at + step + all.length) % all.length]?.focus();
    else if (event.key === 'Escape') {
      onClose();
      before.current?.focus();
    } else return;
    event.preventDefault();
    event.stopPropagation();
  }
  return (
    <div
      ref={box} className={`menu popover ${className}`} role={role} aria-label={label} onKeyDown={keys}
      onBlur={(event) => { if (event.relatedTarget && !box.current?.parentElement?.contains(event.relatedTarget)) onClose(); }}
    >
      {children}
    </div>
  );
}
