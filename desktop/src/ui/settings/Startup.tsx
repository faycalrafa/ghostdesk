import { useState } from 'react';

import type { AppState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';
import { bluetoothKey } from '../web.ts';

export function Startup({ app: { hub, system } }: { app: AppState }) {
  const [stopping, setStopping] = useState(false);
  const ble = hub?.ble;
  const problem = bluetoothKey(ble);
  return (
    <>
      <Card title={t('desk.start')}>
        <SwitchRow label={t('desk.startAtLogin')} text={t('desk.startAtLoginText')} on={Boolean(system?.startAtLogin)} onChange={(on) => void act('startAtLogin', on)} />
      </Card>
      {ble && (
        <Card title={t('hub.route.bluetooth')}>
          <SwitchRow label={t('hub.bt.switch')} text={problem ? t(problem) : t('desk.bluetoothText')} on={ble.on} disabled={ble.state === 'unavailable'} onChange={(on) => void act('bluetooth', on)} />
          {ble.on && ble.state === 'off' && <Row icon="bluetooth" title={t('hub.bt.off')} end={<Button onClick={() => void act('bluetoothPower')}>{t('hub.bt.turnOn')}</Button>} />}
        </Card>
      )}
      <Card title="GhostDesk">
        <Row title={t('desk.running')} text={t('desk.stopText')} end={<Button kind="danger" onClick={() => setStopping(true)}>{t('desk.stopHost')}</Button>} />
      </Card>
      {stopping && (
        <Dialog title={t('desk.stopAsk')} confirm={t('desk.stopHost')} danger onClose={() => setStopping(false)} onConfirm={() => { setStopping(false); void act('stopHost'); }}>
          <p>{t('desk.stopText')}</p>
        </Dialog>
      )}
    </>
  );
}
