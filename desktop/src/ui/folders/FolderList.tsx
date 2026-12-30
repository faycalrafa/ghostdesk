import { useEffect } from 'react';

import type { AppState } from '../../shared/api.ts';
import { quietly } from '../act.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Empty } from '../parts/Empty.tsx';
import { Row } from '../parts/Row.tsx';
import { ListPane } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';

export const MINE = 'mine';

/** Both ways: what this computer shares, and who shares folders with it. */
export function FolderList({ app, devices, chosen }: { app: AppState; devices: Known[]; chosen: string }) {
  const { go } = useNav();
  useEffect(() => { // the host asks who shares while this list is shown
    quietly('folderLook');
    const timer = setInterval(() => quietly('folderLook'), 60_000);
    return () => clearInterval(timer);
  }, []);
  const shares = app.hub?.services.folder?.shares ?? [];
  const from = app.hub?.services.folder?.from;
  const shown = from
    ? from.map((f) => ({ id: f.id, folders: f.folders, online: f.online, dev: devices.find((d) => d.id === f.id) }))
    : devices.filter((device) => device.relation !== 'stranger').map((dev) => ({ id: dev.id, folders: [] as string[], online: dev.online, dev }));
  return (
    <ListPane title={t('hub.folders.title')}>
      <section>
        <Row icon="folder" title={t('hub.folders.mine')} text={t('hub.folders.count', { count: shares.length })} current={chosen === MINE} onClick={() => go({ folder: MINE })} />
      </section>
      <section aria-label={t('desk.fromDevices')}>
        <h2 className="listTitle">{t('desk.fromDevices')}</h2>
        {shown.length === 0 && <Empty small mood="calm" title={t('desk.nobodyShares')} text={t('desk.nobodySharesText')} />}
        {shown.map(({ id, folders, online, dev }) => (
          <Row
            key={id} icon={deviceIcon(dev ?? { type: 'desktop' })} presence={online ? 'on' : 'off'}
            title={shownName(dev?.name ?? t('desk.device'))}
            text={online ? (folders.length ? folders.join(', ') : t('hub.online')) : t('hub.offline')}
            dim={!online} disabled={!online} current={id === chosen} onClick={() => go({ folder: id })}
          />
        ))}
      </section>
    </ListPane>
  );
}
