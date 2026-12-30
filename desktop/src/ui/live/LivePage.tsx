// The live screen page: view and optionally control another device's screen outside a call.

import type { AppState } from '../../shared/api.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Tile } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { SharedScreen } from './SharedScreen.tsx';
import type { LiveView } from './useLive.ts';

export function LivePage({ app, view }: { app: AppState; view: LiveView }) {
  const { go } = useNav();
  const live = view.live!;
  const device = app.hub?.devices?.find((entry) => entry.id === live.device);
  const phone = device?.type === 'phone';
  const shared = live.theirs.screen ? view.theirs.screen : null;
  const windowOnly = live.theirs.what === 'window';
  const numbers = view.stats
    ? t('desk.liveNumbers', { fps: view.stats.fps, ms: view.stats.ms }) : '';
  const slow = t('desk.liveSlow', { name: view.name });
  const stateLine = numbers
    ? (view.slow ? `${numbers} · ${slow}` : numbers)
    : live.looking ? t('desk.finding', { name: view.name })
      : live.state === 'ringing_out' ? t('desk.askingName', { name: view.name })
        : live.state === 'open' && !shared && !live.incoming ? t('desk.liveSlow', { name: view.name })
          : live.got ? t('desk.youControl', { name: view.name })
            : live.given ? t('desk.theyControl', { name: view.name })
              : t('hub.online');

  return (
    <div className="page livePage">
      <PageHead onBack={() => go({ live: false })}>
        <Tile icon={deviceIcon(device)} />
        <div className="headWords">
          <h1 dir="auto">{t('desk.liveTitle', { name: view.name })}</h1>
          <p className="headState" role="status"><span>{stateLine}</span></p>
        </div>
      </PageHead>
      <div className="callStage">
        {shared ? (
          <SharedScreen app={app} device={live.device} name={view.name} track={shared} control={live.got} phone={Boolean(phone)} />
        ) : live.state === 'open' && !live.incoming ? (
          <Empty mood="calm" title={t('desk.liveSlow', { name: view.name })} />
        ) : (
          <Tile icon={deviceIcon(device)} large />
        )}
      </div>
      <div className="liveControls">
        <SwitchRow
          label={t('desk.control')}
          text={windowOnly ? t('desk.liveWindowOnly') : undefined}
          on={live.got}
          disabled={windowOnly || live.state !== 'open'}
          onChange={(on) => view.askControl(on)}
        />
        <Button kind="danger" icon="stop" onClick={view.end}>{t('desk.callStop')}</Button>
      </div>
    </div>
  );
}
