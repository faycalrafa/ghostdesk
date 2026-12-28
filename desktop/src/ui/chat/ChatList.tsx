import type { AppState, ChatMessage, Thread } from '../../shared/api.ts';
import type { Known } from '../devices/deviceModel.ts';
import { shortWhen } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Avatar } from '../parts/Avatar.tsx';
import { faceOf } from '../parts/Face.ts';
import { IconButton } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Icon } from '../parts/Icon.tsx';
import type { IconName } from '../parts/Icon.tsx';
import { Badge, Row } from '../parts/Row.tsx';
import { ListPane } from '../shell/Layout.tsx';
import { lengthText, shownName } from '../web.ts';

export interface ChatEntry { id: string; name: string; device: Known | undefined; thread: Thread | undefined }

/** Conversations, the newest first, then who one could write to. One's own devices are nobody to write to. */
export function chatEntries(threads: Thread[] | undefined, devices: Known[]): { open: ChatEntry[]; others: ChatEntry[] } {
  const known = new Map(devices.map((device) => [device.id, device]));
  const taken = new Set<string>();
  const open = [...(threads ?? [])].sort((a, b) => (b.last?.at ?? 0) - (a.last?.at ?? 0)).flatMap((thread) => {
    const ids = [...new Set([thread.id, ...thread.devices, ...thread.ids ?? []])];
    const theirs = ids.flatMap((id) => known.get(id) ?? []);
    for (const id of ids) taken.add(id);
    if (theirs.some((device) => device.relation === 'own')) return [];
    const device = theirs.find((entry) => entry.online) ?? theirs[0];
    return [{ id: thread.id, name: known.get(thread.id)?.name ?? thread.name, device, thread }];
  });
  // A person once, however many devices are near; an online one leads. A stranger's device without a username is on
  // the Devices page only: a chat is with a person.
  const people = new Set<string>();
  const others = devices
    .filter((device) => !taken.has(device.id) && device.relation !== 'own' && (device.relation !== 'stranger' || device.online && device.user !== ''))
    .sort((a, b) => Number(b.online) - Number(a.online))
    .filter((device) => {
      const person = device.person || device.id;
      return !people.has(person) && people.add(person);
    })
    .map((device) => ({ id: device.id, name: device.user || device.name, device, thread: undefined }));
  return { open, others };
}

export const isOnline = ({ thread, device }: ChatEntry): boolean => Boolean(thread?.online || device?.online);

const PHOTOS = ['image/jpeg', 'image/png', 'image/webp', 'image/gif'];
export const isPicture = (message: ChatMessage): boolean => message.kind === 'file' && Boolean(message.file?.sha) && PHOTOS.includes(message.file?.mime ?? '');

const ASKS: Record<string, [mine: string, theirs: string]> = {
  control: ['desk.youAskedControl', 'desk.askedControl'],
  screen: ['desk.youAskedScreen', 'desk.askedScreen'],
  folders: ['desk.youAskedFolders', 'desk.askedFolders'],
};
/** Who asked for what, as a sentence; `name` is the other one. */
export function askText(message: ChatMessage, name: string): string {
  const words = ASKS[message.text];
  return words ? t(words[message.out ? 0 : 1], { name }) : message.text;
}

/** What a message is in one line, and the sign that goes before it. */
export function summary(message: ChatMessage, name: string): { icon?: IconName; text: string } {
  if (message.kind === 'voice') return { icon: 'mic', text: `${t('desk.voiceMessage')} ${lengthText(message.file?.ms ?? 0)}` };
  if (isPicture(message)) return { icon: 'photo', text: message.text || t('desk.photo') };
  if (message.kind === 'file') return { icon: 'file', text: shownName(message.file?.name) };
  return { text: message.kind === 'ask' ? askText(message, name) : message.text };
}

export function ChatList({ app, devices, chosen }: { app: AppState; devices: Known[]; chosen: string }) {
  const { go, wide } = useNav();
  const { open, others } = chatEntries(app.hub?.services.chat?.threads, devices);
  const row = (entry: ChatEntry) => {
    const { id, name, thread } = entry;
    const last = thread?.last;
    const online = isOnline(entry);
    let text = <span dir="auto">{t(online ? 'hub.online' : 'hub.offline')}</span>;
    if (thread?.blocked) text = <span dir="auto">{t('hub.chat.blocked')}</span>;
    else if (last) {
      const said = summary(last, shownName(name));
      text = (
        <>
          {last.out && last.kind !== 'ask' && `${t('desk.you')} `}
          {said.icon && <Icon name={said.icon} size={14} />}
          <span dir="auto">{said.text}</span>
        </>
      );
    }
    return (
      <Row
        key={id} lead={<Avatar name={shownName(name)} person={id} face={faceOf(app.hub, id)} presence={online ? 'on' : 'off'} />} title={shownName(name)} text={text}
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
  const walkie = app.hub?.services.walkie;
  const channel = walkie?.channel?.direct ? null : walkie?.channel;
  // A narrow window shows the list without the line on top: the call is led back to from here.
  const call = wide ? undefined : app.hub?.services.call;
  const calling = call && (call.state === 'open' || call.state === 'ringing_out') ? call : undefined;
  return (
    <ListPane title={t('desk.chats')} actions={<IconButton icon="radio" label={t('desk.channels')} onClick={() => go({ channels: true })} />}>
      {calling && (
        <section><Row icon="call" presence="busy" title={shownName(calling.name)} text={t('desk.callBack')} onClick={() => go({ call: true })} /></section>
      )}
      {channel && (
        <section><Row icon="radio" presence="busy" title={shownName(channel.name)} text={t('desk.youAreIn')} onClick={() => go({ channels: true, opened: true })} /></section>
      )}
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
