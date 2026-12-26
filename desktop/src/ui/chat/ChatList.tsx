import type { AppState, Thread } from '../../shared/api.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import type { Known } from '../devices/deviceModel.ts';
import { shortWhen } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Empty } from '../parts/Empty.tsx';
import { Badge, Row } from '../parts/Row.tsx';
import { ListPane } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';

export interface ChatEntry { id: string; name: string; device: Known | undefined; thread: Thread | undefined }

/** Conversations, the newest first, then who one could write to. */
export function chatEntries(threads: Thread[] | undefined, devices: Known[]): { open: ChatEntry[]; others: ChatEntry[] } {
  const known = new Map(devices.map((device) => [device.id, device]));
  const open = [...(threads ?? [])].sort((a, b) => (b.last?.at ?? 0) - (a.last?.at ?? 0))
    .map((thread) => ({ id: thread.id, name: known.get(thread.id)?.name ?? thread.name, device: known.get(thread.id), thread }));
  const has = new Set(open.map((entry) => entry.id));
  const others = devices.filter((device) => !has.has(device.id) && (device.relation !== 'stranger' || device.online))
    .map((device) => ({ id: device.id, name: device.name, device, thread: undefined }));
  return { open, others };
}

export function ChatList({ app, devices, chosen }: { app: AppState; devices: Known[]; chosen: string }) {
  const { go } = useNav();
  const { open, others } = chatEntries(app.hub?.services.chat?.threads, devices);
  const row = ({ id, name, device, thread }: ChatEntry) => {
    const last = thread?.last;
    const text = thread?.blocked ? t('hub.chat.blocked') : last ? `${last.out ? `${t('desk.you')} ` : ''}${last.text}` : t(device?.online ? 'hub.online' : 'hub.offline');
    return (
      <Row
        key={id} icon={deviceIcon(device ?? { type: 'phone' })} presence={device?.online ? 'on' : 'off'} title={shownName(name)} text={<span dir="auto">{text}</span>}
        current={id === chosen} dim={Boolean(thread?.blocked)}
        end={(last || thread?.unread) && (
          <span className="chatEnd">
            {last && <time>{shortWhen(last.at)}</time>}
            <Badge count={thread?.blocked ? 0 : thread?.unread ?? 0} label={t('hub.chat.unread', { count: thread?.unread ?? 0 })} />
          </span>
        )}
        onClick={() => go({ chat: id })}
      />
    );
  };
  return (
    <ListPane title={t('desk.chats')}>
      {open.length + others.length === 0 && <Empty small mood="calm" title={t('hub.none')} text={t('desk.noneText')} />}
      {open.length > 0 && <section aria-label={t('desk.chats')}>{open.map(row)}</section>}
      {others.length > 0 && (
        <section aria-label={t('desk.newChat')}>
          <h2 className="listTitle">{t('desk.newChat')}</h2>
          {others.map(row)}
        </section>
      )}
    </ListPane>
  );
}
