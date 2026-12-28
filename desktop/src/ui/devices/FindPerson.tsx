// Add somebody by username and device code: look for them over the Internet, then ask them. The second tab of `AddPerson`.

import { useEffect, useRef, useState } from 'react';

import type { Answer, AppState } from '../../shared/api.ts';
import { act, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { t } from '../i18n.ts';

const hexOf = (text: string) => text.replace(/[^0-9a-f]/gi, '').slice(0, 16).toUpperCase();
/** 16 hex digits in groups of four, as a device code is shown. */
export const groupedCode = (text: string) => (hexOf(text).match(/.{1,4}/g) ?? []).join('-');
export const codeReady = (text: string) => hexOf(text).length === 16;

type Found = Answer<'netFind'>['found'];

/** The words of the dialog's button, what it does and the fields above it. */
export function useFindByName({ hub, nearby }: AppState, onClose: () => void) {
  const [user, setUser] = useState('');
  const [code, setCode] = useState('');
  const [searching, setSearching] = useState(false);
  const [slow, setSlow] = useState(false);
  const [found, setFound] = useState<Found | null>(null);
  const [error, setError] = useState('');
  const live = useRef(true);
  useEffect(() => {
    live.current = true;
    return () => { live.current = false; };
  }, []);
  useEffect(() => {
    if (!searching) return undefined;
    const timer = setTimeout(() => setSlow(true), 300);
    return () => {
      clearTimeout(timer);
      setSlow(false);
    };
  }, [searching]);

  const off = !hub?.services.net?.on;
  const noAccount = !nearby?.account;
  const name = user.trim();

  async function look() {
    setSearching(true);
    setError('');
    try {
      const answer = await bridge().call('netFind', name, code);
      if (live.current) setFound(answer.found);
    } catch (failure) {
      if (live.current) setError((failure as Error).message || t('hub.failed'));
    }
    if (live.current) setSearching(false);
  }
  async function ask(id: string) {
    if (!await act('friendAsk', id)) return;
    say(t('hub.asked'));
    onClose();
  }
  const change = (set: (text: string) => void, text: string) => {
    set(text);
    setFound(null);
    setError('');
  };
  const field = (label: string, value: string, set: (text: string) => void, more: object) => (
    <label className="field">
      <span className="fieldLabel">{label}</span>
      <input className="input" value={value} autoComplete="off" spellCheck={false} disabled={searching} onChange={(event) => set(event.target.value)} {...more} />
    </label>
  );
  let confirm = t('desk.find');
  if (off) confirm = t('desk.turnOn');
  else if (found) confirm = t('desk.addAsFriend');
  return {
    confirm,
    ready: off || Boolean(found) || (!noAccount && !searching && name !== '' && codeReady(code)),
    onConfirm: () => (off ? act('netSet', { on: true }) : found ? ask(found.id) : look()),
    body: (
      <>
        {off && <p>{t('desk.turnOnFirst')}</p>}
        {!off && noAccount && <p>{t('desk.netAccountFirst')}</p>}
        {!off && !noAccount && (
          <>
            {field(t('desk.username'), user, (text) => change(setUser, text), { autoFocus: true, maxLength: 32 })}
            {field(t('desk.findCode'), code, (text) => change(setCode, groupedCode(text)), { inputMode: 'text' })}
            <div role="status">
              {searching && <p>{t('desk.finding', { name })}</p>}
              {slow && <progress className="progress" aria-label={t('desk.finding', { name })} />}
              {found && <p dir="auto">{`${found.name} · ${groupedCode(found.id)}`}</p>}
              {error && <p className="fieldError">{error}</p>}
            </div>
          </>
        )}
      </>
    ),
  };
}
