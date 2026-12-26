import type { Walkie } from '../../shared/api.ts';
import { act } from '../act.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { ChannelPage } from './Channel.tsx';

const NOTES: Record<string, string> = { unpaired: 'unpaired', kicked: 'kicked', full: 'full', declined: 'declined', permission: 'declined' };

/** Why the last channel ended, or nothing. */
export function noteText(walkie: Walkie): string {
  const { note } = walkie;
  return note && note !== 'busy' && note !== 'wait' ? t(`hub.walkie.${NOTES[note] ?? 'ended'}`) : '';
}

export function WalkiePage({ walkie, devices }: { walkie: Walkie; devices: Known[] }) {
  const { wide } = useNav();
  if (walkie.on && walkie.channel && !walkie.channel.direct) return <ChannelPage key={walkie.channel.id} walkie={walkie} devices={devices} />;
  return (
    <div className="page">
      {!wide && <PageTitle title={t('desk.channels')} />}
      {walkie.on ? <Empty mood="calm" title={noteText(walkie) || t('desk.walkieReady')} text={t('desk.walkieReadyText')} /> : (
        <Empty mood="sleep" title={t('desk.walkieOff')} text={t('hub.walkie.off')}>
          <Button kind="primary" size="large" icon="power" onClick={() => void act('walkieOn', true)}>{t('desk.turnOn')}</Button>
        </Empty>
      )}
    </div>
  );
}
