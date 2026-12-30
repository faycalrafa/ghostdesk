import { useRef, useState } from 'react';

import type { AppState, NetRelayState, ServerState } from '../../shared/api.ts';
import { act, say } from '../act.ts';
import { day } from '../format.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { readQr } from '../qr.ts';
import { shownName } from '../web.ts';
import { ServerSheet } from './ServerPeople.tsx';

const toMs = (at: number) => (at > 1e12 ? at : at * 1000);

export const isServerLink = (link: string): boolean => link.trim().startsWith('lightsout://server?');

/** Host portion of a `lightsout://server?v=1&u=<wss>&c=...` link, or `""` when invalid. */
export function serverHost(link: string): string {
  const trimmed = link.trim();
  if (!isServerLink(trimmed)) return '';
  try {
    const query = new URLSearchParams(trimmed.slice('lightsout://server?'.length));
    const target = query.get('u') ?? '';
    if (!target.startsWith('wss://')) return '';
    return new URL(target).host;
  } catch {
    return '';
  }
}

export function serverStatusText(server: ServerState, relay: NetRelayState | undefined, sourceId: string): string {
  if (server.state === 'month' || (relay?.why === 'month' && sourceId !== '' && server.id === sourceId)) {
    const till = server.limitTill ?? relay?.till ?? 0;
    return t('desk.serverMonth', { date: till ? day(toMs(till)) : '' });
  }
  if (server.state === 'private') return t('desk.serverPrivate');
  if (server.state === 'up') return t('desk.serverConnected');
  return t('desk.serverUnreachable');
}

function friendNameOf(by: string, app: AppState): string {
  if (!by) return '';
  const friend = app.hub?.friends?.find((entry) => entry.key === by || entry.devices.includes(by));
  if (friend) return shownName(friend.user || friend.name);
  const device = app.hub?.devices.find((entry) => entry.id === by);
  return device ? shownName(device.name) : by.slice(0, 8);
}

/** Confirmation dialog shown before storing a `lightsout://server` link. */
export function ServerAskDialog({ link, onClose }: { link: string; onClose: () => void }) {
  const host = serverHost(link);
  const confirm = async () => {
    const added = await act('serverAdd', link.trim());
    if (added) {
      say(t('desk.serverConnected'));
      onClose();
    }
  };
  return (
    <Dialog title={t('desk.serverAsk', { host: host || t('desk.servers') })} confirm={t('desk.add')} ready={Boolean(host)} onClose={onClose} onConfirm={confirm}>
      <p>{t('desk.serverAskText')}</p>
    </Dialog>
  );
}

function AddServerDialog({ onClose, onReady }: { onClose: () => void; onReady: (link: string) => void }) {
  const [link, setLink] = useState('');
  const [error, setError] = useState('');
  const file = useRef<HTMLInputElement>(null);

  const paste = async () => {
    const text = await act('pasteCode') as unknown;
    if (typeof text === 'string') {
      setLink(text);
      setError('');
    }
  };

  const picture = async (blob: Blob) => {
    const text = await readQr(blob);
    if (text && isServerLink(text)) {
      setLink(text);
      setError('');
    } else {
      setError(t('desk.noQr'));
    }
  };

  const host = serverHost(link);
  return (
    <Dialog
      title={t('desk.serverAdd')}
      confirm={t('desk.add')}
      ready={Boolean(host)}
      onClose={onClose}
      onConfirm={() => onReady(link.trim())}
    >
      <label className="field">
        <span className="fieldLabel">{t('desk.serverLink')}</span>
        <input
          className="input"
          value={link}
          autoFocus
          autoComplete="off"
          spellCheck={false}
          maxLength={1024}
          placeholder="lightsout://server?v=1&u=..."
          onChange={(e) => { setLink(e.target.value); setError(''); }}
        />
      </label>
      <div className="calloutButtons">
        <Button icon="paste" onClick={() => void paste()}>{t('desk.pasteCode')}</Button>
        <Button icon="qr" onClick={() => file.current?.click()}>{t('desk.loadQr')}</Button>
        <input
          ref={file}
          type="file"
          accept="image/*"
          hidden
          onChange={(e) => {
            const [chosen] = e.target.files ?? [];
            e.target.value = '';
            if (chosen) void picture(chosen);
          }}
        />
      </div>
      {error && <p className="fieldError">{error}</p>}
    </Dialog>
  );
}

/** Settings → Over the internet → Servers. */
export function Servers({ app }: { app: AppState }) {
  const net = app.hub?.services.net;
  const servers = net?.servers ?? [];
  const sourceId = net?.directory?.source?.id ?? '';
  const [adding, setAdding] = useState(false);
  const [pending, setPending] = useState('');
  const [openId, setOpenId] = useState('');
  const [removing, setRemoving] = useState<ServerState | null>(null);
  const openServer = servers.find((entry) => entry.id === openId) ?? null;

  const remove = async () => {
    if (!removing) return;
    if (await act('serverRemove', removing.id)) setRemoving(null);
  };

  return (
    <>
      {servers.length === 0 ? (
        <Empty mood="calm" title={t('desk.serverEmpty')} text={t('desk.serverEmptyText')}>
          <Button kind="primary" onClick={() => setAdding(true)}>{t('desk.serverAdd')}</Button>
        </Empty>
      ) : (
        <Card>
          {servers.map((server) => {
            const status = serverStatusText(server, net?.relay, sourceId);
            const from = server.by ? t('desk.serverFrom', { name: friendNameOf(server.by, app) }) : '';
            const owns = !server.by || server.role === 'owner' || server.role === 'own';
            return (
              <Row
                key={`${server.id}:${server.url}`}
                icon="node"
                title={[server.id, server.region].filter(Boolean).join(' · ')}
                text={[status, from].filter(Boolean).join(' · ')}
                presence={server.state === 'up' ? 'on' : 'off'}
                end={owns ? <Icon name="forward" size={18} /> : undefined}
                onClick={owns ? () => setOpenId(server.id) : undefined}
              />
            );
          })}
          <div className="row">
            <Button kind="primary" onClick={() => setAdding(true)}>{t('desk.serverAdd')}</Button>
          </div>
        </Card>
      )}
      <Card title={t('desk.serverSees')}>
        <div className="row">
          <p className="rowText">{t('desk.serverSeesText')}</p>
        </div>
      </Card>
      {adding && (
        <AddServerDialog
          onClose={() => setAdding(false)}
          onReady={(link) => { setAdding(false); setPending(link); }}
        />
      )}
      {pending && <ServerAskDialog link={pending} onClose={() => setPending('')} />}
      {openServer && (
        <ServerSheet
          app={app}
          server={openServer}
          onClose={() => setOpenId('')}
          onRemove={() => { setOpenId(''); setRemoving(openServer); }}
        />
      )}
      {removing && (
        <Dialog
          title={t('desk.serverRemove', { name: removing.id })}
          confirm={t('desk.unpair')}
          danger
          onClose={() => setRemoving(null)}
          onConfirm={() => void remove()}
        >
          <p>{t('desk.serverRemoveText')}</p>
        </Dialog>
      )}
    </>
  );
}
