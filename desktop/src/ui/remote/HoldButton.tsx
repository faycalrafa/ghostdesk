import { useEffect, useRef } from 'react';
import type { ReactNode } from 'react';

interface HoldProps {
  label: string; className: string; onDown: () => void; onUp: () => void; children?: ReactNode; pressed?: boolean;
}

/** A button that is down as long as it is held. The keyboard and a screen reader press it once. */
export function HoldButton({ label, className, onDown, onUp, children, pressed }: HoldProps) {
  const down = useRef(false);
  const up = useRef(onUp);
  up.current = onUp;
  const lift = () => {
    if (!down.current) return;
    down.current = false;
    up.current();
  };
  useEffect(() => () => { if (down.current) up.current(); }, []);
  return (
    <button
      type="button" className={className} aria-label={label} title={label} aria-pressed={pressed}
      onMouseDown={(event) => event.preventDefault() /* the typing place keeps the keyboard */}
      onPointerDown={(event) => {
        if (event.button !== 0) return;
        event.currentTarget.setPointerCapture(event.pointerId);
        down.current = true;
        onDown();
      }}
      onPointerUp={lift} onPointerCancel={lift} onLostPointerCapture={lift}
      onClick={(event) => {
        if (event.detail !== 0) return; // a pointer has done it already
        onDown();
        onUp();
      }}
    >
      {children ?? label}
    </button>
  );
}
