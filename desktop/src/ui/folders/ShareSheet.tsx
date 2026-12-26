import { useState } from 'react';

import type { Level, Share } from '../../shared/api.ts';
import { act } from '../act.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog, Sheet } from '../parts/Dialog.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { Choice, SwitchRow } from '../parts/Switch.tsx';
import { LEVELS, shownName } from '../web.ts';
import { readablePath, sharedWith } from './Shares.tsx';

export function ShareSheet({ share, devices, onClose }: { share: Share; devices: Known[]; onClose: () => void }) {
  const [stopping, setStopping] = useState(false);
  const known = devices.filter((device) => device.relation !== 'stranger');
  const ticked = sharedWith(share, devices).map((device) => device.id);
  const tick = (id: string, on: boolean) => void act('shareDevices', share.id, on ? [...ticked, id] : ticked.filter((entry) => entry !== id));
  return (
    <>
      <Sheet title={shownName(share.name)} onClose={onClose} foot={<Button kind="danger" size="large" onClick={() => setStopping(true)}>{t('hub.folders.stop')}</Button>}>
        <p className="sheetPath selectable">{readablePath(share.path)}</p>
        <Card title={t('hub.folders.who')}>
          {known.map((device) => (
            <SwitchRow
              key={device.id} label={shownName(device.name)} text={t(device.relation === 'own' ? 'hub.own' : 'hub.friend')} on={ticked.includes(device.id)}
              onChange={(on) => tick(device.id, on)}
            />
          ))}
          {known.length === 0 && <Row title={t('hub.folders.noDevices')} />}
        </Card>
        {ticked.length === 0 && known.length > 0 && <p className="sheetNote warn">{t('hub.folders.nobody')}</p>}
        <Card title={t('hub.folders.may')}>
          <Choice<Level>
            name={t('hub.folders.may')} value={share.level} onChange={(level) => void act('shareLevel', share.id, level)}
            options={(LEVELS as Level[]).map((level) => ({ value: level, label: t(`hub.folders.level.${level}`), text: t(`hub.folders.levelHint.${level}`) }))}
          />
        </Card>
      </Sheet>
      {stopping && (
        <Dialog
          title={t('desk.stopShareAsk', { name: shownName(share.name) })} confirm={t('hub.folders.stop')} danger onClose={() => setStopping(false)}
          onConfirm={() => {
            onClose();
            void act('shareRemove', share.id);
          }}
        >
          <p>{t('desk.stopShareText')}</p>
        </Dialog>
      )}
    </>
  );
}
