import { useEffect, useId, useRef } from 'react';
import type { FormEvent, ReactNode } from 'react';

import { t } from '../i18n.ts';
import { Button, IconButton } from './Button.tsx';

interface FrameProps { title: string; onClose: () => void; className: string; children: ReactNode; close?: boolean }

/** The browser's own dialog: it holds the focus and closes with Escape. */
export function Frame({ title, onClose, className, children, close = false }: FrameProps) {
  const element = useRef<HTMLDialogElement>(null);
  const heading = useId();
  useEffect(() => {
    const dialog = element.current;
    dialog?.showModal();
    return () => dialog?.close();
  }, []);
  return (
    <dialog
      ref={element} className={className} aria-labelledby={heading}
      onCancel={(e) => { e.preventDefault(); onClose(); }}
      onPointerDown={(e) => { if (e.target === e.currentTarget) onClose(); }}
    >
      <div className="dialogInside">
        <header className="dialogHead">
          <h2 id={heading} dir="auto">{title}</h2>
          {close && <IconButton icon="close" label={t('desk.close')} onClick={onClose} />}
        </header>
        {children}
      </div>
    </dialog>
  );
}

interface DialogProps {
  title: string; confirm: string; danger?: boolean; ready?: boolean; onClose: () => void; onConfirm: () => void | Promise<unknown>;
  children?: ReactNode;
}

/** A question with two answers. It closes after the answer. */
export function Dialog({ title, confirm, danger = false, ready = true, onClose, onConfirm, children }: DialogProps) {
  function submit(event: FormEvent) {
    event.preventDefault();
    if (ready) void onConfirm();
  }
  return (
    <Frame title={title} onClose={onClose} className="dialog">
      <form onSubmit={submit}>
        {children && <div className="dialogBody">{children}</div>}
        <footer className="dialogFoot">
          <Button onClick={onClose}>{t('hub.folders.cancel')}</Button>
          <button type="submit" className={`button ${danger ? 'danger solid' : 'primary'} normal`} disabled={!ready}>
            <span className="buttonText">{confirm}</span>
          </button>
        </footer>
      </form>
    </Frame>
  );
}

/** More about one thing, from the right side of the window. */
export function Sheet({ title, onClose, foot, children }: { title: string; onClose: () => void; foot?: ReactNode; children: ReactNode }) {
  return (
    <Frame title={title} onClose={onClose} className="sheet" close>
      <div className="sheetBody">{children}</div>
      {foot && <footer className="sheetFoot">{foot}</footer>}
    </Frame>
  );
}
