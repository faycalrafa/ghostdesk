import { useState } from 'react';

import type { AppState } from '../../shared/api.ts';
import { act, copy } from '../act.ts';
import { SessionRow } from '../devices/Activity.tsx';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';
import { shownName } from '../web.ts';

/** The ports that the host takes: its own and two that are in use elsewhere are left out. */
export function portOk(text: string): boolean {
  const port = Number(text);
  return /^\d{4,5}$/.test(text) && port >= 1024 && port <= 65535 && ![7442, 7443, 17581].includes(port);
}

export const directUrl = (address: string, port: number, code: string) => `http://${address}:${port}/t/${code}`;

export function DirectLink({ app: { status, system, hub } }: { app: AppState }) {
  const [chosen, setChosen] = useState('');
  const [shown, setShown] = useState(false);
  const [port, setPort] = useState<string | null>(null);
  const [renewing, setRenewing] = useState(false);
  const direct = status?.direct;
  const addresses = system?.addresses ?? [];
  const address = addresses.includes(chosen) ? chosen : addresses[0] ?? '127.0.0.1';
  const sessions = status?.sessions ?? [];
  const nameOf = (id?: string) => shownName(hub?.devices.find((device) => device.id === id)?.name);
  const typed = port ?? String(direct?.port ?? '');
  const savePort = async () => { if (await act('directPort', Number(typed))) setPort(null); };
  return (
    <>
      <Card note={t('desk.directNote')}>
        <SwitchRow label={t('desk.directSwitch')} text={t('desk.directText')} on={Boolean(direct?.enabled)} disabled={!direct} onChange={(on) => void act('directOn', on)} />
        {direct?.error && <p className="cardProblem" role="status">{direct.error}</p>}
      </Card>
      {direct?.enabled && (
        <Card title={t('desk.link')}>
          <div className="linkPlace">
            <code className="linkText selectable">{directUrl(address, direct.port, shown ? direct.token : '••••••')}</code>
            <Button kind="primary" icon="copy" onClick={() => void copy(directUrl(address, direct.port, direct.token))}>{t('desk.copyLink')}</Button>
          </div>
          {addresses.length > 1 && (
            <Row
              title={t('desk.address')} text={t('desk.addressText')}
              end={<select className="select" value={address} aria-label={t('desk.address')} onChange={(event) => setChosen(event.target.value)}>{addresses.map((entry) => <option key={entry}>{entry}</option>)}</select>}
            />
          )}
          <Row
            title={t('desk.sessionCode')} text={<span className="secret">{shown ? direct.token : '••••••'}</span>}
            end={(
              <>
                <Button onClick={() => setShown(!shown)}>{t(shown ? 'gp.hide' : 'gp.show')}</Button>
                <Button onClick={() => void copy(direct.token)}>{t('desk.copy')}</Button>
                <Button icon="refresh" onClick={() => setRenewing(true)}>{t('desk.newCode')}</Button>
              </>
            )}
          />
          <form className="row" onSubmit={(event) => { event.preventDefault(); if (portOk(typed)) void savePort(); }}>
            <label className="rowWords" htmlFor="directPort">
              <span className="rowTitle">{t('desk.port')}</span>
              <span className={portOk(typed) ? 'rowText' : 'rowText warn'}>{t('desk.portText')}</span>
            </label>
            <span className="rowEnd">
              <input id="directPort" className="input portInput" inputMode="numeric" maxLength={5} value={typed} onChange={(event) => setPort(event.target.value.replace(/\D/g, ''))} />
              {port !== null && port !== String(direct.port) && <button type="submit" className="button primary normal" disabled={!portOk(typed)}><span className="buttonText">{t('hub.folders.save')}</span></button>}
            </span>
          </form>
        </Card>
      )}
      {status?.url && (
        <Card title="Tailscale" note={t('desk.tailscaleNote')}>
          <Row title={status.url.replace(/^https:\/\//, '')} text={status.networkError || t('desk.tailscaleText')} end={<Button icon="copy" onClick={() => void copy(status.url)}>{t('desk.copyLink')}</Button>} />
        </Card>
      )}
      <Card title={t('desk.connected')}>
        {sessions.length === 0 && <Row title={t('desk.nobodyConnected')} />}
        {sessions.map((session) => <SessionRow key={session.id} session={session} title={nameOf(session.deviceId) || session.clientIp || t('desk.viewer')} />)}
      </Card>
      {renewing && (
        <Dialog title={t('desk.newCodeAsk')} confirm={t('desk.newCode')} onClose={() => setRenewing(false)} onConfirm={() => { setRenewing(false); void act('directCode'); }}>
          <p>{t('desk.newCodeText')}</p>
        </Dialog>
      )}
    </>
  );
}
