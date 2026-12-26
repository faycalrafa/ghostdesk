import { useCallback, useEffect, useRef, useState } from 'react';

import { t } from '../i18n.ts';
import { Icon } from '../parts/Icon.tsx';
import { KIND, createTyping, key } from '../web.ts';
import { HoldButton } from './HoldButton.tsx';
import { ALT, CTRL, MODIFIERS, ROWS, createPresser, modsOf, shortcut, stateOf, tapped, used } from './keysModel.ts';
import type { Sticky } from './keysModel.ts';
import type { Sender } from './useRemote.ts';

/** Rows of keys with modifiers that stay down, and this computer's keyboard while it is switched over. */
export function Keys({ sender, disabled, note }: { sender: Sender; disabled: boolean; note: string }) {
  const [row, setRow] = useState<keyof typeof ROWS>('normal');
  const [sticky, setSticky] = useState<Sticky>({});
  const [capturing, setCapturing] = useState(false);
  const now = useRef(sticky);
  now.current = sticky;
  const field = useRef<HTMLTextAreaElement>(null);

  const send = useCallback((code: string, mods: number, down: boolean) => {
    if (down) sender.hold(`key ${code}`, key(true, mods, code), key(false, mods, code));
    else sender.release(`key ${code}`);
  }, [sender]);
  const [presser] = useState(() => createPresser({ key: send, mods: () => modsOf(now.current), used: () => setSticky(used) }));
  useEffect(() => {
    window.addEventListener('blur', presser.releaseAll);
    return () => {
      window.removeEventListener('blur', presser.releaseAll);
      presser.releaseAll();
    };
  }, [presser]);

  // One letter with a modifier of the rows goes as its key; everything else as it was typed.
  useEffect(() => {
    const place = field.current!;
    const typed = {
      ...sender,
      push(packet: Uint8Array | null) {
        const combined = packet?.[0] === KIND.text ? shortcut(new TextDecoder().decode(packet.subarray(1)), modsOf(now.current)) : null;
        if (!combined) {
          sender.push(packet as never);
          return;
        }
        send(...combined, true);
        send(...combined, false);
        setSticky(used);
      },
    };
    createTyping(place, typed as never);
    const clear = (event: Event) => { if (!(event as InputEvent).isComposing) place.value = ''; };
    place.addEventListener('input', clear);
    return () => place.removeEventListener('input', clear);
  }, [sender, send]);

  const stop = useCallback(() => {
    setCapturing(false);
    field.current?.blur();
  }, []);
  useEffect(() => {
    if (!capturing) return undefined;
    const press = (event: KeyboardEvent) => {
      if (event.ctrlKey && event.altKey && event.key.toLowerCase() === 'q') {
        event.preventDefault();
        event.stopPropagation();
        stop();
      } else if (event.code === 'Escape') { // in the field it would only leave it
        event.preventDefault();
        event.stopPropagation();
        const mods = (event.ctrlKey ? CTRL : 0) | (event.altKey ? ALT : 0);
        if (!event.repeat) send('Escape', mods, true);
      }
    };
    const lift = (event: KeyboardEvent) => { if (event.code === 'Escape') send('Escape', 0, false); };
    window.addEventListener('keydown', press, true);
    window.addEventListener('keyup', lift, true);
    return () => {
      window.removeEventListener('keydown', press, true);
      window.removeEventListener('keyup', lift, true);
      sender.release('key Escape');
    };
  }, [capturing, send, sender, stop]);
  useEffect(() => { if (disabled) stop(); }, [disabled, stop]);

  const modes = [['fn', 'Fn'], ['f', 'F1–12']] as const;
  return (
    <div className={capturing ? 'keys capturing' : 'keys'} inert={disabled}>
      <textarea
        ref={field} className="typingPlace" aria-label={t('hub.remote.typeHere')} tabIndex={-1} autoComplete="off" spellCheck={false}
        onFocus={() => setCapturing(true)} onBlur={() => { if (document.hasFocus()) setCapturing(false); }}
      />
      <button
        type="button" className="captureButton" aria-pressed={capturing} onMouseDown={(event) => event.preventDefault()}
        onClick={() => (capturing ? stop() : field.current?.focus())}
      >
        <Icon name="keyboard" />
        <span className="captureWords">
          <strong>{t(capturing ? 'desk.keyboardOn' : 'desk.keyboardUse')}</strong>
          <small>{note || t(capturing ? 'desk.keyboardOnText' : 'desk.keyboardUseText')}</small>
        </span>
        <kbd>Ctrl Alt Q</kbd>
      </button>
      <div className={row === 'f' ? 'keyLine functionLine' : 'keyLine'}>
        {ROWS[row].map((spec) => (
          <HoldButton key={spec.code} className="keyCap" label={spec.label} onDown={() => presser.press(spec)} onUp={() => presser.release(spec.code)} />
        ))}
      </div>
      <div className="keyLine">
        {MODIFIERS.map(([mod, label]) => (
          <button
            key={mod} type="button" className={`keyCap mod ${stateOf(sticky, mod)}`} aria-pressed={stateOf(sticky, mod) !== 'off'}
            title={t('desk.stickyHint')} onMouseDown={(event) => event.preventDefault()} onClick={() => setSticky((was) => tapped(was, mod))}
          >
            {label}
          </button>
        ))}
        {modes.map(([mode, label]) => (
          <button
            key={mode} type="button" className={row === mode ? 'keyCap mod once' : 'keyCap mod'} aria-pressed={row === mode}
            onMouseDown={(event) => event.preventDefault()} onClick={() => setRow((was) => (was === mode ? 'normal' : mode))}
          >
            {label}
          </button>
        ))}
      </div>
    </div>
  );
}
