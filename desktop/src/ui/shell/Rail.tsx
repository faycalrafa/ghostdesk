import { t } from '../i18n.ts';
import { TABS, useNav } from '../nav.ts';
import type { Tab } from '../nav.ts';
import { Icon } from '../parts/Icon.tsx';
import type { IconName } from '../parts/Icon.tsx';
import { Badge } from '../parts/Row.tsx';

const ITEMS: Record<Tab, { icon: IconName; label: string }> = {
  devices: { icon: 'devices', label: 'hub.devices' },
  chats: { icon: 'chat', label: 'desk.chats' },
  folders: { icon: 'folder', label: 'hub.folders.title' },
  walkie: { icon: 'radio', label: 'desk.radio' },
  settings: { icon: 'settings', label: 'desk.settings' },
};

interface RailProps { unread: number; onAir: boolean; update: boolean }

/** The five parts of the window: at the left, or at the bottom of a narrow window. */
export function Rail({ unread, onAir, update }: RailProps) {
  const { place, go } = useNav();
  return (
    <nav className="rail" aria-label="GhostDesk">
      {TABS.map((tab, i) => (
        <button
          key={tab} type="button" className="railItem" data-tab={tab} aria-current={place.tab === tab ? 'page' : undefined}
          title={`Ctrl+${i + 1}`} aria-keyshortcuts={`Control+${i + 1}`}
          onClick={() => go(place.tab === tab ? { tab, opened: tab === 'walkie' } : { tab })}
        >
          <span className="railIcon">
            <Icon name={ITEMS[tab].icon} size={22} />
            {tab === 'chats' && <Badge count={unread} label={t('hub.chat.unread', { count: unread })} />}
            {tab === 'walkie' && onAir && <span className="railDot" />}
            {tab === 'settings' && update && <span className="railDot" />}
          </span>
          <span className="railLabel">{t(ITEMS[tab].label)}</span>
        </button>
      ))}
    </nav>
  );
}
