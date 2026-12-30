import { useEffect, useState } from 'react';

import type { AppState, TailscalePeer } from '../../shared/api.ts';
import { act, quietly, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { useDrop } from '../drop.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Menu } from '../parts/Menu.tsx';
import { Card, Row, Tile } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { Activity } from './Activity.tsx';
import { blockedWhy, reachOf } from './blocked.ts';
import { contactOf, deviceIcon, deviceTiles, kindKey, peerStateLine, stateLine } from './deviceModel.ts';
import type { Action, Known } from './deviceModel.ts';
import { control, QuickPaste } from './quick.tsx';

export async function sendFiles(device: string, paths?: string[]) {
  const files = paths ?? await bridge().pickFiles();
  if (files.length) await act('nearbySend', device, files);
}

function Manage({ device }: { device: Known }) {
  const [ending, setEnding] = useState(false);
  const name = shownName(device.name);
  const own = device.relation === 'own';
  const danger = <Button kind="danger" onClick={() => setEnding(true)}>{t(own ? 'desk.unpair' : 'hub.endFriend')}</Button>;
  const askFriend = async () => { if (await act('friendAsk', device.id)) say(t('hub.asked')); };
  return (
    <Card title={t('desk.manage')}>
      {device.removed && (
        <Row title={t('desk.removed')} text={t('desk.removedText')} end={<Button onClick={() => void act('pairAgain', device.id)}>{t('desk.pairAgain')}</Button>} />
      )}
      {device.relation === 'friend' && (
        <SwitchRow label={t('hub.letControl')} on={device.remote} onChange={(on) => void act('friendRemote', device.id, on)} />
      )}
      {device.relation === 'stranger' && !device.removed && (
        <Row
          title={t('desk.friendTitle')} text={t('desk.friendText')}
          end={<Button icon="friend" disabled={!device.online} onClick={() => void askFriend()}>{t('hub.addFriend')}</Button>}
        />
      )}
      {own && <Row title={t('hub.own')} text={t('desk.unpairText')} end={danger} />}
      {device.relation === 'friend' && <Row title={t('hub.friend')} text={t('desk.friendEndText')} end={danger} />}
      {ending && (
        <Dialog
          title={t(own ? 'desk.unpairAsk' : 'desk.friendEndAsk', { name })} confirm={t(own ? 'desk.unpair' : 'hub.endFriend')} danger
          onClose={() => setEnding(false)}
          onConfirm={() => {
            setEnding(false);
            void act(own ? 'unpair' : 'friendEnd', device.id);
          }}
        >
          <p>{t(own ? 'desk.unpairText' : 'desk.friendEndText')}</p>
        </Dialog>
      )}
    </Card>
  );
}

export function DevicePage({ app, device }: { app: AppState; device: Known }) {
  const { go } = useNav();
  const name = shownName(device.name);
  const can = app.hub?.services.can?.devices.find((d) => d.id === device.id);
  useEffect(() => {
    if (!device.online) return;
    const look = () => quietly('canLook', device.id);
    look();
    const timer = setInterval(look, 60_000);
    return () => clearInterval(timer);
  }, [device.id, device.online]);
  const { over, handlers } = useDrop(device.online && !device.removed, (paths) => void sendFiles(device.id, paths));
  const asking = app.nearby?.access.some((a) => a.peerId === device.id && !a.incoming && a.state === 'waiting');
  const run: Record<Action, () => void> = {
    live: () => void act('liveStart', device.id, 'view'),
    screen: () => go({ view: 'screen' }),
    control: () => void (device.type === 'phone' ? act('liveStart', device.id, 'control') : control(device)),
    remote: () => go({ view: 'remote' }),
    chat: () => go({ tab: 'chats', chat: contactOf(app.hub?.services.chat?.threads, device.id) }),
    send: () => void sendFiles(device.id),
    folders: () => go({ tab: 'folders', folder: device.id }),
    av: () => go({ view: 'av' }),
    cast: () => go({ view: 'cast' }),
  };
  const warn = device.removed || device.mismatch || device.lookalike;
  const friend = app.hub?.friends?.find((entry) => entry.key === device.person);
  const owner = device.relation === 'own' ? '' : shownName(friend?.user || device.user);
  const about = owner ? [owner, stateLine(device)]
    : [stateLine(device), t(kindKey(device)), device.relation !== 'stranger' && t(`hub.${device.relation}`)];
  return (
    <div className={over ? 'page dropping' : 'page'} {...handlers}>
      <PageHead>
        <Tile icon={deviceIcon(device)} large />
        <div className="headWords">
          <h1 dir="auto">{name}</h1>
          <p className={warn ? 'headState warn' : 'headState'}>
            {!warn && <span className={device.online ? 'dot on' : 'dot'} />}
            <span>{(warn ? [stateLine(device)] : about).filter(Boolean).join(' · ')}</span>
          </p>
        </div>
        {device.code && <span className="codeChip plainChip">{device.code}</span>}
        <Menu
          label={t('desk.manage')}
          items={[
            { label: t('desk.connection'), icon: 'info', onClick: () => go({ view: 'connection' }) },
            ...(device.type !== 'phone' ? [{
              label: t('desk.copyControlUrl'),
              icon: 'copy' as const,
              onClick: () => {
                void (async () => {
                  if (await act('copyControlUrl', device.id)) say(t('desk.copyingUrl', { name }));
                })();
              },
            }] : []),
          ]}
        />
      </PageHead>
      <div className="pageBody">
        <div className="tiles">
          {deviceTiles(device, app.hub?.services).map(({ action, icon, label }) => {
            const why = blockedWhy(action, device, can, reachOf(app, device.id));
            const busy = action === 'control' && asking;
            return (
              <button
                key={action} type="button" className="actionTile"
                disabled={busy || undefined} aria-disabled={why ? true : undefined} title={why ?? undefined}
                data-action={action} onClick={why ? () => say(why) : run[action]}
              >
                <Icon name={icon} size={22} />
                <span>{busy ? t('desk.asking') : label}</span>
              </button>
            );
          })}
          <QuickPaste device={device} app={app} tile />
        </div>
        <Activity app={app} device={device} />
        {device.online && !device.removed && (
          <div className="dropPlace">
            <Icon name="send" size={18} />
            <span>{t(over ? 'desk.dropNow' : 'desk.dropHere', { name })}</span>
          </div>
        )}
        <Manage device={device} />
      </div>
    </div>
  );
}

export function PeerPage({ peer }: { peer: TailscalePeer }) {
  const name = shownName(peer.name);
  const copyPeer = async () => {
    if (await act('copyPeerUrl', peer.id)) say(t('desk.copied'));
  };
  return (
    <div className="page">
      <PageHead>
        <Tile icon="computer" large />
        <div className="headWords">
          <h1 dir="auto">{name}</h1>
          <p className="headState">
            <span className="dot on" />
            <span>{peerStateLine(peer)}</span>
          </p>
        </div>
        <Menu
          label={t('desk.manage')}
          items={[{ label: t('desk.copyControlUrl'), icon: 'copy', onClick: () => void copyPeer() }]}
        />
      </PageHead>
      <div className="pageBody">
        <div className="tiles">
          <button
            type="button" className="actionTile" data-action="control"
            onClick={() => void act('openPeer', peer.id)}
          >
            <Icon name="control" size={22} />
            <span>{t('desk.control')}</span>
          </button>
        </div>
      </div>
    </div>
  );
}
