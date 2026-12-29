// The buttons of a row that start something without opening its page.

import { useEffect, useState } from 'react';

import type { AppState, Person } from '../../shared/api.ts';
import { act, say } from '../act.ts';
import { t } from '../i18n.ts';
import { IconButton } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { shownName } from '../web.ts';
import { personTitle } from './deviceModel.ts';
import type { Known } from './deviceModel.ts';

/** Asks to control a computer. The main process opens the viewer when it is allowed. */
export async function control(device: Known) {
  if (await act('connect', device.id)) say(t('desk.askingName', { name: shownName(device.name) }));
}

const inCall = (app: AppState) => (app.hub?.services.call?.state ?? 'idle') !== 'idle';
const inLive = (app: AppState) => (app.hub?.services.live?.state ?? 'idle') !== 'idle';

/** Control of one device: an own or a friend's phone is opened live, a computer is asked. */
export function QuickControl({ device, app }: { device: Known; app: AppState }) {
  const phone = device.type === 'phone';
  if (device.removed || (phone && ((device.relation !== 'own' && device.relation !== 'friend') || !app.hub?.services.live))) return null;
  const asking = app.nearby?.access.some((a) => a.peerId === device.id && !a.incoming && a.state === 'waiting');
  return (
    <IconButton
      icon="control" label={t('desk.controlOf', { name: shownName(device.name) })}
      disabled={!device.online || (phone && inLive(app)) || asking}
      onClick={() => void (phone ? act('liveStart', device.id, 'control') : control(device))}
    />
  );
}

/** A friend can be called from here when this is so. */
export const canCall = (person: Person, app: AppState) => !inCall(app) && (person.online || Boolean(app.hub?.services.net?.on));

export function QuickCall({ person, app }: { person: Person; app: AppState }) {
  if (person.old) return null;
  return (
    <IconButton
      icon="call" label={t('desk.call', { name: personTitle(person) })} disabled={!canCall(person, app)}
      onClick={() => void act('callStart', person.key)}
    />
  );
}

/** What is said of a paste that ended; `why` "" when it arrived. */
export function pasteWords(why: string, name: string): string {
  if (!why) return t('desk.pasted', { name });
  if (why === 'empty') return t('desk.clipEmpty');
  if (why === 'large' || why === 'limit') return t('desk.clipLarge');
  if (why === 'unpaired' || why === 'invalid' || why === 'unsupported') return t('desk.updateApp', { name });
  if (why === 'busy' || why === 'hidden') return t(`desk.why.${why}`);
  if (why === 'connection' || why === 'quiet' || why === 'timeout') return t('desk.why.connection');
  return t('desk.pasteFailed', { name });
}

/** This computer's clipboard into that of an own device: an icon on its row, a tile on its page. */
export function QuickPaste({ device, app, tile }: { device: Known; app: AppState; tile?: boolean }) {
  const [sent, setSent] = useState('');
  const name = shownName(device.name);
  const entry = app.hub?.services.clip?.sends.find((one) => one.id === sent);
  useEffect(() => {
    if (!entry || entry.state === 'sending') return;
    say(pasteWords(entry.state === 'done' ? '' : entry.why, name), entry.state !== 'done');
    setSent('');
  }, [entry?.state]);
  if (device.removed || device.relation !== 'own') return null;
  const paste = async () => {
    const result = await act('clipSend', device.id);
    if (result?.why) say(pasteWords(result.why, name), true);
    else if (result?.send) setSent(result.send);
  };
  const label = t('desk.pasteTo', { name });
  if (!tile) return <IconButton icon="paste" label={label} disabled={!device.online} onClick={() => void paste()} />;
  return (
    <button type="button" className="actionTile" data-action="paste" disabled={!device.online} onClick={() => void paste()}>
      <Icon name="paste" size={22} />
      <span>{label}</span>
    </button>
  );
}
