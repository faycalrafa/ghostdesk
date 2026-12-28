// Add somebody: by the code that finds them (typed, pasted or read from a picture), or by username.

import { useEffect, useRef, useState } from 'react';
import type { ReactNode } from 'react';

import type { Answer, AppState } from '../../shared/api.ts';
import { act, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Tabs } from '../parts/Tabs.tsx';
import { codeName, readQr } from '../qr.ts';
import { groupedCode, useFindByName } from './FindPerson.tsx';

type Found = Answer<'netOpen'>['found'];

const ME = 'lightsout://me/';
/** The friend code of a phone: opening it asks them, so it waits for a click. */
/** As the host reads a code: without white space. */
const compact = (code: string) => code.replace(/[ \t\r\n]/g, '');
export const asksAtOnce = (code: string) => compact(code).startsWith('lightsout://add');
const findsAtOnce = (code: string) => compact(code).startsWith(ME);

interface AddPersonProps { app: AppState; initial?: string; onClose: () => void }

export function AddPerson({ app, initial = '', onClose }: AddPersonProps) {
  const [tab, setTab] = useState<'code' | 'name'>('code');
  const code = useByCode(app, initial, tab === 'code', onClose);
  const name = useFindByName(app, onClose);
  const part = tab === 'code' ? code : name;
  return (
    <Dialog title={t('desk.addPerson')} confirm={part.confirm} ready={part.ready} onClose={onClose} onConfirm={part.onConfirm}>
      <Tabs
        label={t('desk.addPerson')} value={tab} onChange={setTab}
        options={[{ value: 'code', label: t('desk.addCode') }, { value: 'name', label: t('desk.addName') }]}
      />
      {part.body}
    </Dialog>
  );
}

interface Part { confirm: string; ready: boolean; onConfirm: () => void | Promise<unknown>; body: ReactNode }

function useByCode({ hub }: AppState, initial: string, shown: boolean, onClose: () => void): Part {
  const [code, setCode] = useState(initial);
  const [searching, setSearching] = useState(false);
  const [found, setFound] = useState<Found | null>(null);
  const [error, setError] = useState('');
  const file = useRef<HTMLInputElement>(null);
  const round = useRef(0);

  const change = (text: string) => {
    round.current += 1;
    setCode(text);
    setSearching(false);
    setFound(null);
    setError('');
  };

  async function look(text: string) {
    change(text);
    const mine = round.current;
    setSearching(true);
    try {
      const answer = await bridge().call('netOpen', text.trim());
      if (mine !== round.current) return;
      if (asksAtOnce(text)) {
        say(answer.friends ? t('desk.nowFriends', { name: answer.found.name }) : t('hub.asked'));
        onClose();
        return;
      }
      setFound(answer.found);
    } catch (failure) {
      if (mine !== round.current) return;
      setError((failure as Error).message || t('hub.failed'));
    }
    setSearching(false);
  }
  /** A code that arrived whole: searched at once, unless that would ask somebody. */
  const arrived = (text: string) => (findsAtOnce(text) ? void look(text) : change(text));

  async function picture(blob: Blob) {
    const text = await readQr(blob);
    if (text && text.length <= 1024) arrived(text);
    else setError(t('desk.noQr'));
  }
  async function paste() {
    const text = await act('pasteCode') as unknown;
    if (typeof text === 'string') arrived(text);
  }

  useEffect(() => {
    if (initial) arrived(initial);
    return () => { round.current += 1; };
  }, []);
  // A picture can be dropped on the window or pasted while the code is asked for.
  useEffect(() => {
    if (!shown) return undefined;
    const take = (event: Event, files: FileList | undefined) => {
      const image = [...files ?? []].find((one) => one.type.startsWith('image/'));
      if (!image) return;
      event.preventDefault();
      void picture(image);
    };
    const over = (event: DragEvent) => { if (event.dataTransfer?.types.includes('Files')) event.preventDefault(); };
    const drop = (event: DragEvent) => take(event, event.dataTransfer?.files);
    const pasted = (event: ClipboardEvent) => take(event, event.clipboardData?.files);
    document.addEventListener('dragover', over);
    document.addEventListener('drop', drop);
    document.addEventListener('paste', pasted);
    return () => {
      document.removeEventListener('dragover', over);
      document.removeEventListener('drop', drop);
      document.removeEventListener('paste', pasted);
    };
  }, [shown]);

  const friend = found?.relation === 'friend';
  const known = found ? hub?.devices.find((device) => device.id === found.id) : undefined;
  const way = ['lan', 'direct', 'tailnet', 'bluetooth'].includes(known?.route ?? '') ? t(`hub.route.${known!.route}`) : '';
  async function ask(id: string) {
    if (!await act('friendAsk', id)) return;
    say(t('hub.asked'));
    onClose();
  }
  const adds = asksAtOnce(code);
  return {
    confirm: found || adds ? t('desk.addAsFriend') : t('desk.find'),
    ready: !searching && !friend && (Boolean(found) || code.trim().startsWith('lightsout://')),
    onConfirm: () => (found ? ask(found.id) : look(code)),
    body: (
      <>
        <label className="field">
          <span className="fieldLabel">{t('desk.codeField')}</span>
          <input
            className="input" value={code} autoFocus autoComplete="off" spellCheck={false} maxLength={1024}
            onChange={(event) => {
              const next = event.target.value;
              // Many characters at once were pasted; typing waits for the button.
              if (next.length - code.length > 16) arrived(next);
              else change(next);
            }}
          />
        </label>
        <div className="calloutButtons">
          <Button icon="paste" onClick={() => void paste()}>{t('desk.pasteCode')}</Button>
          <Button icon="qr" onClick={() => file.current?.click()}>{t('desk.loadQr')}</Button>
          <input
            ref={file} type="file" accept="image/*" hidden
            onChange={(event) => {
              const [chosen] = event.target.files ?? [];
              event.target.value = '';
              if (chosen) void picture(chosen);
            }}
          />
        </div>
        <div role="status">
          {searching && <p dir="auto">{t('desk.finding', { name: codeName(code) || '…' })}</p>}
          {searching && <progress className="progress" aria-label={t('desk.finding', { name: codeName(code) || '…' })} />}
          {found && <p dir="auto">{[found.name, groupedCode(found.id), way].filter(Boolean).join(' · ')}</p>}
          {friend && <p>{t('desk.alreadyFriend')}</p>}
          {error && <p className="fieldError">{error}</p>}
        </div>
      </>
    ),
  };
}
