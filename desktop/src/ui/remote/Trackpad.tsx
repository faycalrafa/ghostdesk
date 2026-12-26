import { useEffect, useRef } from 'react';

import { t } from '../i18n.ts';
import { Icon } from '../parts/Icon.tsx';
import { button, createTrackpad } from '../web.ts';
import { HoldButton } from './HoldButton.tsx';
import type { Sender } from './useRemote.ts';

/** The surface of web/hub/remote-pad.js, and the three buttons of a mouse below it. */
export function Trackpad({ sender, disabled, note }: { sender: Sender; disabled: boolean; note: string }) {
  const surface = useRef<HTMLDivElement>(null);
  useEffect(() => {
    const pad = createTrackpad(surface.current!, sender);
    window.addEventListener('blur', pad.release);
    return () => {
      window.removeEventListener('blur', pad.release);
      pad.release();
    };
  }, [sender]);
  const click = (index: number) => ({
    onDown: () => sender.hold(`click ${index}`, button(index, true), button(index, false)),
    onUp: () => sender.release(`click ${index}`),
  });
  return (
    <div className="trackpad" inert={disabled}>
      <div ref={surface} className="trackSurface" role="application" aria-label={t('hub.remote.trackpad')}>
        <p className="trackHint"><Icon name="trackpad" size={22} /><span>{note || t('hub.remote.padHint')}</span></p>
      </div>
      <div className="trackButtons">
        <HoldButton className="keyCap" label={t('gp.mouseLeft')} {...click(0)}><span className="mouseSign left" /></HoldButton>
        <HoldButton className="keyCap" label={t('gp.mouseMiddle')} {...click(1)}><span className="mouseSign" /></HoldButton>
        <HoldButton className="keyCap" label={t('gp.mouseRight')} {...click(2)}><span className="mouseSign right" /></HoldButton>
      </div>
    </div>
  );
}
