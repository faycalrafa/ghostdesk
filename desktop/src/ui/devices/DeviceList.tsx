import { useState } from 'react';

import type { AppState, HubState } from '../../shared/api.ts';
import { act, copy, say } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { runningCount } from '../transfers/transfersModel.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Row } from '../parts/Row.tsx';
import type { Presence } from '../parts/Row.tsx';
import { ListPane } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { AddPerson } from './AddPerson.tsx';
import { FriendRows, RequestRows, StrangerRows } from './PeopleRows.tsx';
import { QuickControl, QuickPaste } from './quick.tsx';
import { deviceIcon, ownWays, peerStateLine, peopleGroups, stateLine, tailscalePeers } from './deviceModel.ts';
import type { Known } from './deviceModel.ts';

/** What happens with a device now, in place of its state. */
export function activityOf(device: Known, { hub, nearby, status }: AppState): string {
  const move = nearby?.transfers.find((m) => m.peerId === device.id && m.state === 'active');
  if (move) {
    const percent = move.total ? Math.floor((move.done / move.total) * 100) : 0;
    return t(move.incoming ? 'desk.receivingPercent' : 'desk.sendingPercent', { percent });
  }
  if (status?.sessions.some((session) => session.deviceId === device.id)) return t('desk.controlsThis');
  if (hub?.services.remote?.controllers.some((entry) => entry.id === device.id)) return t('desk.controlsThis');
  if (nearby?.access.some((a) => a.peerId === device.id && !a.incoming && a.state === 'waiting')) return t('desk.asking');
  return '';
}

const presenceOf = (device: Known, busy: boolean): Presence => (busy ? 'busy' : device.online ? 'on' : 'off');

function OwnComputer({ app, hub, who }: { app: AppState; hub: HubState; who: string }) {
  const { go } = useNav();
  const ways = ownWays(app);
  const setting = ways.includes('internet') ? 'privacy' : 'internet';
  const copyMine = async () => {
    const mine = await act('netCode');
    if (mine) await copy(mine.text);
  };
  return (
    <footer className="ownComputer">
      <button type="button" className="ownWords" onClick={() => go({ tab: 'settings', setting })}>
        <span className="ownName" dir="auto">{hub.self.name}</span>
        <span className="rowText">{[who, ...ways.map((way) => t(`hub.route.${way}`))].join(' · ')}</span>
      </button>
      <button type="button" className="codeChip" title={t('desk.copyCode')} onClick={() => void copy(hub.self.code)}>
        {hub.self.code}
      </button>
      <IconButton icon="copy" label={t('desk.copyMyCode')} onClick={() => void copyMine()} />
    </footer>
  );
}

export function DeviceList({ app, devices, chosen }: { app: AppState; devices: Known[]; chosen: string }) {
  const { go } = useNav();
  const [finding, setFinding] = useState(false);
  const { hub, nearby, status } = app;
  const people = peopleGroups(app);
  const moves = hub?.services.transfers?.list ?? [];
  const tsPeers = tailscalePeers(app.peers, devices, nearby);
  const shownIds = new Set([...devices.map((d) => d.id.toLowerCase()), ...tsPeers.map((p) => p.id.toLowerCase())]);
  const shownNames = new Set([...devices.map((d) => d.name.toLowerCase()), ...tsPeers.map((p) => p.name.toLowerCase())]);
  const asleep = (status?.wakeablePeers ?? []).filter((peer) => {
    const pid = (peer.id ?? '').toLowerCase();
    const pname = (peer.name ?? '').toLowerCase();
    return (!pid || !shownIds.has(pid)) && (!pname || !shownNames.has(pname));
  });
  const setUp = nearby && !nearby.account && !nearby.setupDone;
  const wake = async (peer: string) => { if (await act('wake', peer)) say(t('desk.wakeSent')); };
  return (
    <ListPane
      title={t('hub.devices')}
      actions={(
        <>
          <IconButton icon="swap" label={runningCount(moves) ? `${t('desk.transfers')} (${runningCount(moves)})` : t('desk.transfers')} className={runningCount(moves) ? 'marked' : ''} onClick={() => go({ device: '', person: '', view: 'transfers' })} />
          <IconButton icon="personAdd" label={t('desk.addPerson')} onClick={() => setFinding(true)} />
          <IconButton icon="qr" label={t('desk.addByCode')} onClick={() => go({ tab: 'settings', setting: 'code' })} />
        </>
      )}
      foot={hub && <OwnComputer app={app} hub={hub} who={t(`desk.who.${nearby?.who ?? 'everyone'}`)} />}
    >
      {hub?.services.net?.relay?.why === 'month' && (
        <section className="callout" role="status">
          <span className="rowText">{t('desk.serverMonthNotice')}</span>
        </section>
      )}
      {setUp && (
        <section className="callout">
          <span className="rowTitle">{t('desk.setUpTitle')}</span>
          <span className="rowText">{t('desk.setUpText')}</span>
          <span className="calloutButtons">
            <Button kind="primary" onClick={() => go({ tab: 'settings', setting: 'account' })}>{t('desk.setUp')}</Button>
            <Button kind="quiet" onClick={() => void act('accountLater')}>{t('desk.later')}</Button>
          </span>
        </section>
      )}
      {devices.length === 0 && people.friends.length === 0 && people.requests.length === 0 && people.asked.length === 0 && tsPeers.length === 0 && asleep.length === 0 && <Empty small mood="searching" title={t('hub.none')} text={t('desk.noneText')} />}
      <RequestRows requests={people.requests} />
      {people.own.length > 0 && (
        <section aria-label={t('desk.myDevices')}>
          <h2 className="listTitle">{t('desk.myDevices')}</h2>
          {people.own.map((device) => {
            const activity = activityOf(device, app);
            return (
              <div key={device.id} className="personLine" onContextMenu={(e) => { e.preventDefault(); go({ device: device.id, view: 'connection' }); }}>
                <Row
                  icon={deviceIcon(device)} presence={presenceOf(device, Boolean(activity))} title={shownName(device.name)}
                  text={activity || stateLine(device)} current={device.id === chosen} dim={!device.online}
                  onClick={() => go({ device: device.id })}
                />
                <QuickControl device={device} app={app} />
                <QuickPaste device={device} app={app} />
              </div>
            );
          })}
        </section>
      )}
      <FriendRows app={app} friends={people.friends} asked={people.asked} chosen={chosen} />
      <StrangerRows app={app} strangers={people.strangers} chosen={chosen} />
      {tsPeers.length > 0 && (
        <section aria-label={t('desk.tailscalePeers')}>
          <h2 className="listTitle">{t('desk.tailscalePeers')}</h2>
          {tsPeers.map((peer) => {
            const key = `ts:${peer.id}`;
            return (
              <Row
                key={key} icon={deviceIcon({ type: peer.deviceType || 'desktop' })} presence="on"
                title={shownName(peer.name)} text={peerStateLine(peer)} current={key === chosen}
                onClick={() => go({ device: key })}
              />
            );
          })}
        </section>
      )}
      {asleep.length > 0 && (
        <section aria-label={t('desk.asleep')}>
          <h2 className="listTitle">{t('desk.asleep')}</h2>
          {asleep.map((peer) => (
            <Row
              key={peer.id} icon="computer" presence="off" title={shownName(peer.name)} text={t('hub.offline')}
              end={<Button icon="power" onClick={() => void wake(peer.id || peer.name)}>{t('desk.wake')}</Button>}
            />
          ))}
        </section>
      )}
      {finding && <AddPerson app={app} onClose={() => setFinding(false)} />}
    </ListPane>
  );
}
