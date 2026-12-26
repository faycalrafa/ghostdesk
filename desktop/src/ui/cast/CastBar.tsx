import type { AppState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { castState, shownName, timeText } from '../web.ts';
import { useClock } from './useClock.ts';

/** The cast that runs, below every page but its own. */
export function CastBar({ app }: { app: AppState }) {
  const { place, go } = useNav();
  const cast = castState(app.hub?.services.cast);
  const now = useClock(app.hub?.services.cast);
  if (cast.phase !== 'casting' || (place.tab === 'devices' && place.view === 'cast')) return null;
  const names = cast.receivers.filter((receiver) => receiver.state !== 'closed').map((receiver) => shownName(receiver.name)).join(', ');
  const [first] = cast.receivers;
  return (
    <section className="castBar" aria-label={t('hub.cast.title')}>
      <button type="button" className="castBarWords" onClick={() => go({ tab: 'devices', ...(first ? { device: first.id } : {}), view: 'cast' })}>
        <Icon name="cast" />
        <span className="rowWords">
          <span className="rowTitle" dir="auto">{cast.title}</span>
          <span className="rowText">{[names, cast.live ? '' : timeText(now)].filter(Boolean).join(' · ')}</span>
        </span>
      </button>
      <IconButton
        icon={cast.playing ? 'pause' : 'play'} label={t(cast.playing ? 'hub.cast.pause' : 'hub.cast.play')}
        onClick={() => void act('castCommand', cast.playing ? 'pause' : 'play')}
      />
      <Button onClick={() => void act('castStop')}>{t('hub.cast.stop')}</Button>
    </section>
  );
}
