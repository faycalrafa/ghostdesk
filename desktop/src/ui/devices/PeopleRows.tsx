// The rows of the device list that are about people and not about one device.

import type { AppState, PersonRequest } from '../../shared/api.ts';
import { act, say } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Avatar } from '../parts/Avatar.tsx';
import { IconButton } from '../parts/Button.tsx';
import { Badge, Row } from '../parts/Row.tsx';
import { activityOf } from './DeviceList.tsx';
import { deviceIcon, personTitle, stateLine } from './deviceModel.ts';
import type { AskedRow, FriendRow, StrangerRow } from './deviceModel.ts';
import { QuickCall } from './quick.tsx';

export const friendState = ({ online, way }: { online: boolean; way: string }) =>
  [t(online ? 'hub.online' : 'hub.offline'), online && way].filter(Boolean).join(' · ');

export function RequestRows({ requests }: { requests: PersonRequest[] }) {
  if (requests.length === 0) return null;
  return (
    <section className="personRequests" aria-label={t('desk.requests')}>
      <h2 className="listTitle">{t('desk.requests')}</h2>
      {requests.map((request) => {
        const name = personTitle(request);
        return (
          <Row
            key={request.key} lead={<Avatar name={name} person={request.key} face={request.face} />} title={name} text={t('desk.wantsFriend')}
            end={(
              <>
                <IconButton icon="check" label={t('desk.acceptFriend', { name })} onClick={() => void act('friendAccept', request.key)} />
                <IconButton icon="close" label={t('desk.refuseFriend', { name })} onClick={() => void act('friendRefuse', request.key)} />
              </>
            )}
          />
        );
      })}
    </section>
  );
}

export function FriendRows({ app, friends, asked = [], chosen }: { app: AppState; friends: FriendRow[]; asked?: AskedRow[]; chosen: string }) {
  const { go } = useNav();
  if (friends.length === 0 && asked.length === 0) return null;
  return (
    <section aria-label={t('desk.friends')}>
      <h2 className="listTitle">{t('desk.friends')}</h2>
      {friends.map((friend) => {
        const { person, title, unread } = friend;
        const activity = friend.devices.map((device) => activityOf(device, app)).find(Boolean);
        return (
          <div key={person.key} className="personLine">
            <Row
              lead={<Avatar name={title} person={person.key} face={person.face} presence={activity ? 'busy' : friend.online ? 'on' : 'off'} />} title={title}
              text={activity || friendState(friend)} current={person.key === chosen} dim={!friend.online}
              end={<Badge count={unread} label={t('hub.chat.unread', { count: unread })} />}
              onClick={() => go({ person: person.key })}
            />
            <QuickCall person={person} app={app} />
          </div>
        );
      })}
      {asked.map(({ request, device }) => {
        const name = personTitle(request);
        return (
          <div key={request.key} className="personLine">
            <Row
              lead={<Avatar name={name} person={request.key} face={request.face} presence={device?.online ? 'on' : 'off'} />} title={name} text={t('desk.askedFriend')}
              current={device?.id === chosen} dim={!device?.online} onClick={device && (() => go({ device: device.id }))}
            />
            <IconButton icon="close" label={t('desk.takeBack')} onClick={() => void act('friendCancel', request.key)} />
          </div>
        );
      })}
    </section>
  );
}

export function StrangerRows({ app, strangers, chosen }: { app: AppState; strangers: StrangerRow[]; chosen: string }) {
  const { go } = useNav();
  if (strangers.length === 0) return null;
  const ask = async (id: string) => { if (await act('friendAsk', id)) say(t('hub.asked')); };
  return (
    <section aria-label={t('desk.nearby')}>
      <h2 className="listTitle">{t('desk.nearby')}</h2>
      {strangers.map(({ key, title, code, devices, asked }) => {
        const device = devices.find((entry) => entry.online) ?? devices[0]!;
        const activity = activityOf(device, app);
        return (
          <div key={key} className="personLine">
            <Row
              icon={deviceIcon(device)} presence={activity ? 'busy' : device.online ? 'on' : 'off'} title={title}
              text={asked ? t('desk.askedFriend') : activity || code || stateLine(device)}
              current={devices.some((entry) => entry.id === chosen)} dim={!device.online}
              onClick={() => go({ device: device.id })}
            />
            {asked
              ? <IconButton icon="close" label={t('desk.takeBack')} onClick={() => void act('friendCancel', key)} />
              : <IconButton icon="personAdd" label={t('desk.addFriend', { name: title })} disabled={!device.online || device.removed} onClick={() => void ask(device.id)} />}
          </div>
        );
      })}
    </section>
  );
}
