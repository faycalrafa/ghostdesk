// A live screen session stays open when its page is left: a bar on top names it and leads back or stops it.

import type { Live } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { shownName } from '../web.ts';

export function LiveBar({ live, onStop }: { live: Live; onStop: () => void }) {
  const { go } = useNav();
  const name = shownName(live.name);
  if (live.incoming) {
    return (
      <div className="linkBar liveBar">
        <Icon name="screenShare" size={18} />
        <span dir="auto">{t('desk.liveShown', { name })}</span>
        <Button kind="danger" onClick={onStop}>{t('desk.callStop')}</Button>
      </div>
    );
  }
  return (
    <div className="linkBar liveBar">
      <Icon name="screenShare" size={18} />
      <span dir="auto">{t('desk.liveBar', { name })}</span>
      <Button onClick={() => go({ live: true })}>{t('desk.liveBack')}</Button>
      <Button kind="danger" onClick={onStop}>{t('desk.callStop')}</Button>
    </div>
  );
}
