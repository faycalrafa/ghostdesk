import type { AppState, HubState } from '../../shared/api.ts';
import { act, copy, say } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Badge, Row } from '../parts/Row.tsx';
import type { Presence } from '../parts/Row.tsx';
import { ListPane } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { contactOf, deviceGroups, deviceIcon, peerStateLine, stateLine, tailscalePeers } from './deviceModel.ts';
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

function OwnComputer({ hub, who }: { hub: HubState; who: string }) {
  const { go } = useNav();
  return (
    <footer className="ownComputer">
      <button type="button" className="ownWords" onClick={() => go({ tab: 'settings', setting: 'privacy' })}>
        <span className="ownName" dir="auto">{hub.self.name}</span>
        <span className="rowText">{who}</span>
      </button>
      <button type="button" className="codeChip" title={t('desk.copyCode')} onClick={() => void copy(hub.self.code)}>
        {hub.self.code}
      </button>
    </footer>
  );
}

export function DeviceList({ app, devices, chosen }: { app: AppState; devices: Known[]; chosen: string }) {
  const { go } = useNav();
  const { hub, nearby, status } = app;
  const unread = new Map((hub?.services.chat?.threads ?? []).filter((thread) => !thread.blocked).map((thread) => [thread.id, thread.unread]));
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
      foot={hub && <OwnComputer hub={hub} who={t(`desk.who.${nearby?.who ?? 'everyone'}`)} />}
    >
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
      {devices.length === 0 && tsPeers.length === 0 && asleep.length === 0 && <Empty small mood="searching" title={t('hub.none')} text={t('desk.noneText')} />}
      {deviceGroups(devices).map((group) => (
        <section key={group.key} aria-label={t(group.title)}>
          <h2 className="listTitle">{t(group.title)}</h2>
          {group.devices.map((device) => {
            const activity = activityOf(device, app);
            const count = device.relation === 'own' ? 0 : unread.get(contactOf(hub?.services.chat?.threads, device.id)) ?? 0;
            return (
              <Row
                key={device.id} icon={deviceIcon(device)} presence={presenceOf(device, Boolean(activity))} title={shownName(device.name)}
                text={activity || stateLine(device)} current={device.id === chosen} dim={!device.online}
                end={<Badge count={count} label={t('hub.chat.unread', { count })} />}
                onClick={() => go({ device: device.id })}
              />
            );
          })}
        </section>
      ))}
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
    </ListPane>
  );
}
