import { useEffect, useState } from 'react';

import type { AppState } from '../../shared/api.ts';
import { copy, quietly, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { useMediaPath } from '../call/mediaNow.ts';
import { size } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { connectionRows, connectionText } from './connectionModel.ts';
import type { Known } from './deviceModel.ts';

export function ConnectionPage({ app, device }: { app: AppState; device: Known }) {
  const { go } = useNav();
  const can = app.hub?.services.can?.devices.find((d) => d.id === device.id);
  useEffect(() => {
    if (!device.online) return;
    const look = () => quietly('canLook', device.id);
    look();
    const timer = setInterval(look, 60_000);
    return () => clearInterval(timer);
  }, [device.id, device.online]);
  // Only the owner of a server is told how much of the month is used.
  const [usage, setUsage] = useState('');
  const net = app.hub?.services.net;
  const own = net?.servers?.find((entry) => entry.id === net.directory?.source?.id && entry.role === 'owner')?.id ?? '';
  useEffect(() => {
    if (!own) { setUsage(''); return; }
    void bridge().call('serverPeople', own).then(({ bytes, limit }) => {
      setUsage(limit > 0 ? t('desk.serverUsage', { used: size(bytes), limit: size(limit) }) : size(bytes));
    }, () => setUsage(''));
  }, [own]);
  const media = useMediaPath(device.id);
  const groups = connectionRows(device, can, app, media, usage);
  const copyAll = () => void copy(connectionText(groups)).then(() => say(t('desk.copied')));
  return (
    <div className="page">
      <PageHead onBack={() => go({ view: 'home' })}>
        <div className="headWords">
          <h1>{t('desk.connection')}</h1>
          <p className="headState" dir="auto">{shownName(device.name)}</p>
        </div>
        <Button kind="quiet" icon="copy" onClick={copyAll}>{t('desk.copy')}</Button>
      </PageHead>
      <div className="pageBody">
        {groups.map((group) => (
          <Card key={group.title} title={group.title}>
            {group.rows.map((row) => (
              <Row
                key={`${group.title}-${row.label}-${row.value}`}
                title={row.label}
                end={<span className={row.code ? 'codeChip plainChip' : 'rowText'}>{row.value}</span>}
              />
            ))}
          </Card>
        ))}
      </div>
    </div>
  );
}
