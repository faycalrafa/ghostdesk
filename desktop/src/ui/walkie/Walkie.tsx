import type { Walkie } from '../../shared/api.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Empty } from '../parts/Empty.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { ChannelPage } from './Channel.tsx';

const NOTES: Record<string, string> = { unpaired: 'unpaired', kicked: 'kicked', full: 'full', declined: 'declined', permission: 'declined' };

/** Why the last channel ended, or nothing. */
export function noteText(walkie: Walkie): string {
  const { note, by } = walkie;
  if (by && (note === 'declined' || note === 'timeout')) return t('desk.notLetIn', { name: shownName(by) });
  return note && note !== 'busy' && note !== 'wait' ? t(`hub.walkie.${NOTES[note] ?? 'ended'}`) : '';
}

export function WalkiePage({ walkie, devices }: { walkie: Walkie; devices: Known[] }) {
  const { go, wide } = useNav();
  if (walkie.channel && !walkie.channel.direct) return <ChannelPage key={walkie.channel.id} walkie={walkie} devices={devices} />;
  return (
    <div className="page">
      {!wide && <PageTitle title={t('desk.channels')} onBack={() => go({ opened: false })} />}
      <Empty mood="calm" title={noteText(walkie) || t('desk.walkieReady')} text={t('desk.walkieReadyText')} />
    </div>
  );
}
