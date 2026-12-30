import { useEffect, useState } from 'react';

import type { AppState, ServerInviteAnswer, ServerPeopleState, ServerPerson, ServerState } from '../../shared/api.ts';
import { act, copy } from '../act.ts';
import { bridge } from '../bridge.ts';
import { day, size } from '../format.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Sheet } from '../parts/Dialog.tsx';
import { QrCode } from '../parts/QrCode.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';
import { shownName } from '../web.ts';

const toMs = (at: number) => (at > 1e12 ? at : at * 1000);

function labelOf(device: string, app: AppState): string {
  const known = app.hub?.devices.find((d) => d.id === device);
  if (known) return shownName(known.name);
  return device.length > 16 ? `${device.slice(0, 8)}…${device.slice(-4)}` : device;
}

function PersonList({ title, people, app, onDrop }: { title: string; people: ServerPerson[]; app: AppState; onDrop?: (device: string) => void }) {
  if (people.length === 0) return null;
  return (
    <Card title={title}>
      {people.map((person) => (
        <Row
          key={person.device}
          title={labelOf(person.device, app)}
          text={size(person.bytes)}
          end={onDrop && <Button kind="danger" onClick={() => onDrop(person.device)}>{t('desk.unpair')}</Button>}
        />
      ))}
    </Card>
  );
}

interface ServerSheetProps { app: AppState; server: ServerState; onClose: () => void; onRemove: () => void }

/** Details and owner controls for one server. */
export function ServerSheet({ app, server, onClose, onRemove }: ServerSheetProps) {
  const isOwner = server.role === 'owner' || server.role === 'own';
  const [people, setPeople] = useState<ServerPeopleState | null>(null);
  const [error, setError] = useState('');
  const [uses, setUses] = useState('1');
  const [days, setDays] = useState('7');
  const [invite, setInvite] = useState<ServerInviteAnswer | null>(null);

  const load = async () => {
    try {
      setError('');
      setPeople(await bridge().call('serverPeople', server.id));
    } catch (failure) {
      setError((failure as Error).message || t('hub.failed'));
    }
  };

  useEffect(() => {
    if (isOwner && server.state === 'up') void load();
  }, [server.id, server.state, isOwner]);

  const makeInvite = async () => {
    const u = Number(uses);
    const d = Number(days);
    if (!Number.isInteger(u) || u < 1 || u > 50 || !Number.isInteger(d) || d < 1 || d > 90) return;
    const answer = await act('serverInvite', server.id, u, d);
    if (!answer) return;
    setInvite(answer);
    void load();
  };

  const revoke = async (code: string) => {
    if (await act('serverUninvite', server.id, code)) void load();
  };

  const drop = async (device: string) => {
    if (await act('serverDrop', server.id, device)) void load();
  };

  const usage = people && people.limit > 0
    ? t('desk.serverUsage', { used: size(people.bytes), limit: size(people.limit) })
    : '';
  const name = [server.id, server.region].filter(Boolean).join(' · ');

  return (
    <Sheet
      title={name}
      onClose={onClose}
      foot={!server.by ? <Button kind="danger" onClick={onRemove}>{t('desk.serverRemove', { name: server.id })}</Button> : undefined}
    >
      {people && people.limit > 0 && (
        <Card>
          <Row
            title={usage}
            text={<progress className="progress" aria-label={usage} max={people.limit} value={Math.min(people.bytes, people.limit)} />}
          />
        </Card>
      )}
      {!server.by && (
        <Card>
          <SwitchRow
            label={t('desk.serverFriends')}
            on={server.friends}
            onChange={(on) => void act('serverFriends', server.id, on)}
          />
        </Card>
      )}
      {error && <p className="fieldError">{error}</p>}
      {isOwner && (
        <>
          {people && (
            <>
              <PersonList title={t('desk.serverOwn')} people={people.own} app={app} />
              <PersonList title={t('desk.friends')} people={people.friends} app={app} onDrop={(d) => void drop(d)} />
              <PersonList title={t('desk.serverGuests')} people={people.guests} app={app} onDrop={(d) => void drop(d)} />
              {people.invites.length > 0 && (
                <Card title={t('desk.serverInvites')}>
                  {people.invites.map((inv) => (
                    <Row
                      key={inv.code}
                      title={inv.code}
                      text={t('desk.serverInviteLeft', { left: inv.left, date: day(toMs(inv.till)) })}
                      end={<Button kind="danger" onClick={() => void revoke(inv.code)}>{t('desk.serverRevoke')}</Button>}
                    />
                  ))}
                </Card>
              )}
            </>
          )}
          <Card title={t('desk.serverInvite')}>
            <div className="row">
              <label className="field rowWords">
                <span className="fieldLabel">{t('desk.serverInviteUses')}</span>
                <input className="input" type="number" min={1} max={50} value={uses} onChange={(e) => setUses(e.target.value)} />
              </label>
              <label className="field rowWords">
                <span className="fieldLabel">{t('desk.serverInviteDays')}</span>
                <input className="input" type="number" min={1} max={90} value={days} onChange={(e) => setDays(e.target.value)} />
              </label>
            </div>
            <div className="row">
              <Button kind="primary" disabled={server.state !== 'up'} onClick={() => void makeInvite()}>{t('desk.serverInvite')}</Button>
            </div>
            {invite && (
              <div className="codePlace">
                {invite.rows && invite.rows.length > 0 && <QrCode rows={invite.rows} label={t('desk.serverInviteQr')} />}
                <span className="linkText selectable">{invite.link || invite.code}</span>
                <Button icon="copy" onClick={() => void copy(invite.link || invite.code)}>{t('desk.copy')}</Button>
              </div>
            )}
          </Card>
        </>
      )}
    </Sheet>
  );
}
