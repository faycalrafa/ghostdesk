import { useState } from 'react';

import type { AppState } from '../../shared/api.ts';
import { act, say } from '../act.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';

const WORKING = ['checking', 'downloading', 'verifying', 'installing'];

export function updateLine({ status }: AppState): string {
  const update = status?.update;
  if (!update) return '';
  if (update.state === 'error') return t('desk.update.error');
  if (update.state === 'ready') return t('desk.update.ready');
  if (WORKING.includes(update.state)) return t(`desk.update.${update.state}`);
  return update.available ? t('desk.update.available', { version: update.available }) : `v${update.current}`;
}

export function Updates({ app }: { app: AppState }) {
  const [checking, setChecking] = useState(false);
  const { status, system } = app;
  const update = status?.update;
  if (!update) return null;
  const working = checking || WORKING.includes(update.state);
  async function check() {
    setChecking(true);
    const answer = await act('updateCheck');
    setChecking(false);
    if (answer?.ok) say(t('desk.update.checked'));
  }
  const install = update.available && !working;
  const other = system && system.appVersion !== update.current;
  return (
    <>
      <Card note={update.state === 'error' ? undefined : t('desk.update.note')}>
        <Row
          icon="update" title={`GhostDesk ${update.current}`} text={update.error || (update.available || working || update.state !== 'idle' ? updateLine(app) : t('desk.update.latest'))}
          end={install
            ? <Button kind="primary" onClick={() => void act('updateInstall')}>{t(update.state === 'ready' ? 'desk.update.restart' : 'desk.update.install')}</Button>
            : <Button icon="refresh" className={working ? 'turning' : ''} disabled={working} onClick={() => void check()}>{t('desk.update.check')}</Button>}
        />
        <SwitchRow label={t('desk.update.auto')} text={t('desk.update.autoText')} on={update.autoUpdate} onChange={(on) => void act('updateAuto', on)} />
      </Card>
      {update.available && update.notes && (
        <Card title={t('desk.update.notes', { version: update.available })}><p className="notes selectable" dir="auto">{update.notes}</p></Card>
      )}
      {system && (
        <Card title={t('desk.update.app')} note={t('desk.update.appNote')}>
          <Row
            icon="computer" title={`ghostdesk-desktop ${system.appVersion}`} text={other ? <span className="warn">{t('desk.update.differs', { version: update.current })}</span> : t('desk.update.same')}
            end={<Button icon="external" onClick={() => void act('openPage', 'release')}>{t('desk.update.page')}</Button>}
          />
        </Card>
      )}
    </>
  );
}
