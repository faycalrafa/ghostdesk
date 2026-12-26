import { useEffect, useRef, useState } from 'react';

import type { AppState, Share } from '../../shared/api.ts';
import { act } from '../act.ts';
import { bridge } from '../bridge.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Row } from '../parts/Row.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { shareName, shownName } from '../web.ts';
import { ShareSheet } from './ShareSheet.tsx';

/** "Home › Pictures › Lisbon" for a folder of this computer. */
export function readablePath(path: string): string {
  const home = /^\/(?:home\/[^/]+|root)(?=\/|$)/;
  const rest = path.replace(home, '');
  return [...(home.test(path) ? [t('hub.remote.home')] : []), ...rest.split('/').filter(Boolean)].join(' › ');
}

/** Who sees a share: a removed device that is still named does not count. */
export function sharedWith(share: Share, devices: Known[]): Known[] {
  return devices.filter((device) => device.relation !== 'stranger' && share.devices.includes(device.id));
}

export function Shares({ app, devices }: { app: AppState; devices: Known[] }) {
  const [open, setOpen] = useState('');
  const shares = app.hub?.services.folder?.shares ?? [];
  const share = shares.find((entry) => entry.id === open);
  const fresh = useRef<Set<string> | null>(null); // the shares there were before the one just added

  // A new share opens at once, because no device sees it before one is ticked.
  useEffect(() => {
    if (!fresh.current) return;
    const added = shares.find((entry) => !fresh.current?.has(entry.id));
    if (!added) return;
    fresh.current = null;
    setOpen(added.id);
  }, [shares]);

  async function add() {
    const path = await bridge().pickFolder();
    if (!path) return;
    fresh.current = new Set(shares.map((entry) => entry.id));
    if (!await act('shareAdd', path, shareName(path))) fresh.current = null;
  }
  const button = <Button kind="primary" icon="plus" onClick={() => void add()}>{t('hub.folders.share')}</Button>;
  return (
    <div className="page">
      <PageTitle title={t('hub.folders.mine')} text={t('desk.sharesText')} end={shares.length > 0 && button} />
      <div className="pageBody">
        {shares.length === 0 ? <Empty mood="calm" title={t('hub.folders.noShares')} text={t('desk.noSharesText')}>{button}</Empty> : (
          <div className="card">
            {shares.map((entry) => {
              const people = sharedWith(entry, devices);
              return (
                <Row
                  key={entry.id} icon="folder" title={shownName(entry.name)} text={<span title={entry.path}>{readablePath(entry.path)}</span>}
                  end={(
                    <span className="shareEnd">
                      <span className="shareWho">
                        <span>{t(`hub.folders.level.${entry.level}`)}</span>
                        <span className={people.length ? '' : 'warn'}>{people.length ? people.map((device) => shownName(device.name)).join(', ') : t('hub.folders.nobody')}</span>
                      </span>
                      <Icon name="forward" size={18} />
                    </span>
                  )}
                  onClick={() => setOpen(entry.id)}
                />
              );
            })}
          </div>
        )}
      </div>
      {share && <ShareSheet share={share} devices={devices} onClose={() => setOpen('')} />}
    </div>
  );
}
