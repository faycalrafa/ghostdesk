import type { AppState } from '../../shared/api.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Empty } from '../parts/Empty.tsx';
import { Row } from '../parts/Row.tsx';
import { ListPane } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';

export const MINE = 'mine';

/** Both ways: what this computer shares, and the devices whose folders can be looked at. */
export function FolderList({ app, devices, chosen }: { app: AppState; devices: Known[]; chosen: string }) {
  const { go } = useNav();
  const shares = app.hub?.services.folder?.shares ?? [];
  const known = devices.filter((device) => device.relation !== 'stranger');
  return (
    <ListPane title={t('hub.folders.title')}>
      <section>
        <Row icon="folder" title={t('hub.folders.mine')} text={t('hub.folders.count', { count: shares.length })} current={chosen === MINE} onClick={() => go({ folder: MINE })} />
      </section>
      <section aria-label={t('desk.fromDevices')}>
        <h2 className="listTitle">{t('desk.fromDevices')}</h2>
        {known.length === 0 && <Empty small mood="calm" title={t('hub.folders.noDevices')} />}
        {known.map((device) => (
          <Row
            key={device.id} icon={deviceIcon(device)} presence={device.online ? 'on' : 'off'} title={shownName(device.name)} text={t(device.online ? 'hub.online' : 'hub.offline')}
            dim={!device.online} disabled={!device.online} current={device.id === chosen} onClick={() => go({ folder: device.id })}
          />
        ))}
      </section>
    </ListPane>
  );
}
