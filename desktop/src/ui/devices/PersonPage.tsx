import { useState } from 'react';

import type { AppState, Person } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Avatar } from '../parts/Avatar.tsx';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Menu } from '../parts/Menu.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { contactOf, deviceIcon, devicesOf, personTitle, stateLine } from './deviceModel.ts';
import type { Known } from './deviceModel.ts';
import { friendState } from './PeopleRows.tsx';

/** A friend: their devices, and what counts for all of them. */
export function PersonPage({ app, person, devices }: { app: AppState; person: Person; devices: Known[] }) {
  const { go } = useNav();
  const [ending, setEnding] = useState(false);
  const name = personTitle(person);
  const theirs = devicesOf(person, devices);
  const through = theirs.find((device) => device.online && device.through)?.through ?? '';
  const threads = app.hub?.services.chat?.threads;
  const chat = threads?.find((thread) => thread.id === person.key)?.id
    ?? contactOf(threads, (theirs.find((device) => device.online) ?? theirs[0])?.id ?? person.key);
  return (
    <div className="page">
      <PageHead>
        <Avatar name={name} presence={person.online ? 'on' : 'off'} />
        <div className="headWords">
          <h1 dir="auto">{name}</h1>
          <p className="headState">
            <span className={person.online ? 'dot on' : 'dot'} />
            <span>{friendState({ online: person.online, through })}</span>
          </p>
        </div>
        <Menu label={t('desk.manage')} items={[{ label: t('hub.endFriend'), icon: 'trash', danger: true, onClick: () => setEnding(true) }]} />
      </PageHead>
      <div className="pageBody">
        {app.hub?.services.chat && (
          <div><Button icon="chat" onClick={() => go({ tab: 'chats', chat })}>{t('hub.chat.title')}</Button></div>
        )}
        {person.old && <p className="groupNote">{t('desk.updateApp', { name })}</p>}
        {theirs.length > 0 && (
          <Card title={t('desk.devicesOf')}>
            {theirs.map((device) => (
              <Row
                key={device.id} icon={deviceIcon(device)} presence={device.online ? 'on' : 'off'} title={shownName(device.name)}
                text={stateLine(device)} onClick={() => go({ device: device.id })}
              />
            ))}
          </Card>
        )}
        <Card>
          <SwitchRow label={t('desk.friendControl')} on={person.remote} onChange={(on) => void act('friendRemote', person.key, on)} />
        </Card>
        {ending && (
          <Dialog
            title={t('desk.friendEndAsk', { name })} confirm={t('hub.endFriend')} danger onClose={() => setEnding(false)}
            onConfirm={() => {
              setEnding(false);
              void act('friendEnd', person.key);
              go({ person: '', opened: false });
            }}
          >
            <p>{t('desk.friendEndText')}</p>
          </Dialog>
        )}
      </div>
    </div>
  );
}
