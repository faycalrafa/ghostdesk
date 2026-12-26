import { useState } from 'react';

import type { AppState, RemoteSession } from '../../shared/api.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import type { IconName } from '../parts/Icon.tsx';
import { Tabs } from '../parts/Tabs.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { Dpad } from './Dpad.tsx';
import { Keys } from './Keys.tsx';
import { Pad } from './Pad.tsx';
import { Trackpad } from './Trackpad.tsx';
import { useRemote } from './useRemote.ts';

type Part = 'all' | 'trackpad' | 'buttons' | 'keys' | 'gamepad';

const WHY: Record<string, string> = {
  permission: 'declined', declined: 'declined', unavailable: 'unavailable', full: 'full', invalid: 'update',
};
const NEED: Record<string, string> = { accessibility: 'needAccessibility', bluetooth: 'needBluetooth', uinput: 'needUinput' };

/** What the other device still needs, or could not type. */
export function remoteNote(session: RemoteSession, name: string): string {
  const need = NEED[session.need];
  if (need) return t(`hub.remote.${need}`, { name });
  return session.untyped ? t('hub.remote.untyped', { name, count: session.untyped }) : '';
}

export function RemotePage({ app, device }: { app: AppState; device: Known }) {
  const { go, wide } = useNav();
  const [part, setPart] = useState<Part>('all');
  const { sender, session, phase, connect } = useRemote(app, device.id);
  const name = shownName(device.name);
  const shown = wide ? (part === 'gamepad' ? 'gamepad' : 'all') : part === 'all' ? 'trackpad' : part;
  const back = () => go({ view: 'home' });
  const options: { value: Part; label: string; icon?: IconName }[] = wide
    ? [{ value: 'all', label: t('hub.remote.title'), icon: 'remote' }, { value: 'gamepad', label: t('hub.remote.gamepad'), icon: 'gamepad' }]
    : [
      { value: 'trackpad', label: t('hub.remote.trackpad') }, { value: 'buttons', label: t('hub.remote.title') },
      { value: 'keys', label: t('hub.remote.keyboard') }, { value: 'gamepad', label: t('hub.remote.gamepad') },
    ];
  const tabs = <Tabs label={t('hub.remote.title')} value={shown} options={options} onChange={setPart} />;

  let body;
  if (phase !== 'open' || !session) {
    const why = `hub.remote.${WHY[session?.why ?? ''] ?? 'ended'}`;
    body = phase === 'opening'
      ? <Empty mood="listening" title={t('hub.remote.waiting', { name })} text={device.relation === 'friend' ? t('desk.allowThere', { name }) : undefined} />
      : <Empty mood="offline" title={t(why, { name })}><Button kind="primary" size="large" onClick={connect}>{t('hub.remote.connect')}</Button></Empty>;
  } else if (shown === 'gamepad') {
    body = session.gamepad ? <Pad sender={sender} onClose={() => setPart(wide ? 'all' : 'buttons')} /> : <Empty mood="calm" title={t('hub.remote.noGamepad', { name })} />;
  } else {
    const note = remoteNote(session, name);
    const part_ = (which: Part) => shown === 'all' || shown === which;
    body = (
      <>
        {note && <p className="remoteNote" role="status">{note}</p>}
        <div className={shown === 'all' ? 'remoteGrid' : 'remoteGrid one'}>
          {part_('trackpad') && <Trackpad sender={sender} disabled={!session.pointer} note={session.pointer ? '' : t('hub.remote.noPointer', { name })} />}
          {part_('buttons') && <Dpad sender={sender} disabled={!session.nav} />}
          {part_('keys') && <Keys sender={sender} disabled={!session.text} note={session.text ? '' : t('hub.remote.noText', { name })} />}
        </div>
      </>
    );
  }
  return (
    <div className="page">
      <PageTitle title={name} text={t('hub.remote.title')} onBack={back} end={wide && phase === 'open' && tabs} />
      {!wide && phase === 'open' && shown !== 'gamepad' && <div className="partTabs">{tabs}</div>}
      <div className="remoteBody">{body}</div>
    </div>
  );
}
