// The talk key: held by the pointer, by Space, or by a click of a screen reader. It is let go whenever
// this window could no longer notice that the finger went up.

import { useEffect, useRef, useState } from 'react';

import { act } from '../act.ts';
import { holdToTalk } from '../web.ts';
import type { Talk } from '../web.ts';

const ELSEWHERE = 'input, textarea, select, button, summary, a, dialog';

/** `focusedOnly`: Space talks only while the key itself has the focus. */
export function useTalk(focusedOnly = false) {
  const [held, setHeld] = useState(false);
  const talk = useRef<Talk | null>(null);
  talk.current ??= holdToTalk((on) => act('walkieTalk', on));
  const key = useRef<HTMLButtonElement>(null);
  const press = (source: string) => {
    talk.current!.press(source);
    setHeld(true);
  };
  const release = (source: string) => {
    talk.current!.release(source);
    setHeld(talk.current!.held);
  };
  const has = (source: string) => talk.current!.has(source);

  useEffect(() => {
    const letGo = () => {
      talk.current!.releaseAll();
      setHeld(false);
    };
    const hidden = () => { if (document.hidden) letGo(); };
    const down = (event: KeyboardEvent) => {
      if (event.code !== 'Space' || event.ctrlKey || event.altKey || event.metaKey || document.querySelector('dialog[open]')) return;
      const target = event.target as Element;
      if (target !== key.current && (focusedOnly || target.closest?.(ELSEWHERE))) return;
      event.preventDefault();
      if (!event.repeat) press('space');
    };
    const up = (event: KeyboardEvent) => {
      if (event.code !== 'Space' || !has('space')) return;
      event.preventDefault();
      release('space');
    };
    window.addEventListener('keydown', down);
    window.addEventListener('keyup', up);
    window.addEventListener('blur', letGo);
    document.addEventListener('visibilitychange', hidden);
    return () => {
      window.removeEventListener('keydown', down);
      window.removeEventListener('keyup', up);
      window.removeEventListener('blur', letGo);
      document.removeEventListener('visibilitychange', hidden);
      talk.current!.releaseAll(); // the page is left
    };
  }, []);
  return { held, key, press, release, has };
}
