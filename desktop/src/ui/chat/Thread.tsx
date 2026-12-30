import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import type { ReactNode } from 'react';

import type { AppState, Chat, ChatMessage, Talk } from '../../shared/api.ts';
import { act, quietly } from '../act.ts';
import { knownDevices } from '../devices/deviceModel.ts';
import { fullDay } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Avatar } from '../parts/Avatar.tsx';
import { faceOf } from '../parts/Face.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Empty } from '../parts/Empty.tsx';
import { blockedWhy, reachOf } from '../devices/blocked.ts';
import { Menu } from '../parts/Menu.tsx';
import type { MenuItem } from '../parts/Menu.tsx';
import { Badge } from '../parts/Row.tsx';
import { Choice } from '../parts/Switch.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { groupByDay, shownName } from '../web.ts';
import { Bubble } from './Bubble.tsx';
import { isOnline } from './ChatList.tsx';
import type { ChatEntry } from './ChatList.tsx';
import { Composer } from './Composer.tsx';
import { PhotoView } from './Media.tsx';
import type { Opened } from './Media.tsx';
import { sendFiles } from './photo.ts';

const quotes = new Map<string, ChatMessage>(); // for as long as the window lives
const AT_BOTTOM_PX = 24;
const MORE = 100;
const MOST = 1000;

interface MessagesProps { messages: ChatMessage[]; older: (() => void) | undefined; children: (message: ChatMessage, last: boolean) => ReactNode }

/** The list follows new messages only while its end is in sight. */
function Messages({ messages, older, children }: MessagesProps) {
  const log = useRef<HTMLDivElement>(null);
  const follow = useRef(true);
  const fromEnd = useRef<number | null>(null);
  const seen = useRef('');
  const [away, setAway] = useState(false);
  const shown = messages.filter((message) => message.kind !== 'react' && !message.gone);
  const after = away ? shown.slice(shown.findIndex((message) => message.id === seen.current) + 1).filter((message) => !message.out).length : 0;
  const toEnd = () => { if (log.current) log.current.scrollTop = log.current.scrollHeight; };
  useLayoutEffect(() => {
    const el = log.current;
    if (!el) return;
    if (fromEnd.current !== null) {
      el.scrollTop = el.scrollHeight - fromEnd.current;
      fromEnd.current = null;
    } else if (follow.current) toEnd();
  }, [messages]);
  if (!away) seen.current = shown.at(-1)?.id ?? '';
  return (
    <div className="messagesPlace">
      <div
        ref={log} className="messages" role="log" tabIndex={0} aria-label={t('hub.chat.title')}
        onScroll={({ currentTarget: el }) => {
          follow.current = el.scrollHeight - el.scrollTop - el.clientHeight < AT_BOTTOM_PX;
          setAway(!follow.current);
        }}
        onLoadCapture={() => { if (follow.current) toEnd(); }}
      >
        <div className="messagesAll">
          {older && (
            <Button
              kind="quiet" className="older"
              onClick={() => {
                fromEnd.current = log.current ? log.current.scrollHeight - log.current.scrollTop : null;
                older();
              }}
            >
              {t('desk.older')}
            </Button>
          )}
          {groupByDay(shown).map((group) => (
            <section key={group.day}>
              <h2 className="messageDay">{fullDay(group.at)}</h2>
              {group.messages.map((message, i) => {
                const next = group.messages[i + 1];
                return children(message, !next || next.out !== message.out || next.at - message.at > 300_000);
              })}
            </section>
          ))}
        </div>
      </div>
      {away && (
        <span className="toEnd">
          <IconButton icon="down" label={after ? t('hub.chat.unread', { count: after }) : t('hub.chat.title')} onClick={toEnd} />
          <Badge count={after} label={t('hub.chat.unread', { count: after })} />
        </span>
      )}
    </div>
  );
}

/** Whether this person's calls ring here. */
function CallsDialog({ id, name, talk, onClose }: { id: string; name: string; talk: Talk; onClose: () => void }) {
  const [value, setValue] = useState<'ask' | 'off'>(talk === 'off' ? 'off' : 'ask');
  const title = t('desk.callsFrom', { name });
  return (
    <Dialog title={title} confirm={t('hub.folders.save')} onClose={onClose} onConfirm={() => { onClose(); void act('chatTalk', id, value); }}>
      <Choice name={title} value={value} onChange={setValue} options={[{ value: 'ask', label: t('desk.callsRing') }, { value: 'off', label: t('desk.callsOff') }]} />
    </Dialog>
  );
}

const NOTHING: Chat = { threads: [], open: { id: '', more: false, messages: [] }, recording: null, playing: null, fetches: [], voice: false };

export function ThreadPage({ app, entry }: { app: AppState; entry: ChatEntry }) {
  const { go } = useNav();
  const [asked, setAsked] = useState<'' | 'clear' | 'calls'>('');
  const [deleting, setDeleting] = useState('');
  const [picture, setPicture] = useState<Opened | null>(null);
  const [quote, setQuote] = useState(() => quotes.get(entry.id));
  const { id, device, thread } = entry;
  const name = shownName(entry.name);
  const online = isOnline(entry);
  const blocked = Boolean(thread?.blocked);
  const full = thread?.v2 !== false;
  const chat = app.hub?.services.chat ?? NOTHING;
  const open = app.hub?.services.chat?.open;
  const loaded = open?.id === id;
  const kept = useRef<Chat['open']>({ id, more: false, messages: [] });
  if (loaded) kept.current = open; // another window may take the thread: keep what is here
  const { messages, more: hasOlder } = kept.current;
  const limit = useRef(MORE);
  const answer = (message: ChatMessage | undefined) => {
    if (message) quotes.set(id, message);
    else quotes.delete(id);
    setQuote(message);
  };

  // The host is told which thread is in front of the user, so that its messages count as read.
  useEffect(() => {
    const tell = () => quietly('chatOpen', document.hidden ? '' : id, limit.current);
    tell();
    document.addEventListener('visibilitychange', tell);
    window.addEventListener('focus', tell);
    return () => {
      document.removeEventListener('visibilitychange', tell);
      window.removeEventListener('focus', tell);
      quietly('chatOpen', '');
    };
  }, [id]);
  const forgotten = open !== undefined && open.id === '';
  useEffect(() => { if (forgotten && !document.hidden) quietly('chatOpen', id, limit.current); }, [forgotten, id]); // GhostDesk was restarted

  const items: MenuItem[] = [
    ...(device ? [{ label: t('desk.chatInfo'), icon: 'info' as const, onClick: () => go({ tab: 'devices', device: device.id, view: 'connection' }) }] : []),
    ...(device ? [{ label: t('desk.showDevice'), icon: 'devices' as const, onClick: () => go({ tab: 'devices', device: device.id }) }] : []),
    ...(thread && full && !blocked ? [{ label: t('desk.callsFrom', { name }), icon: 'call' as const, onClick: () => setAsked('calls') }] : []),
    ...(thread?.last ? [{ label: t('hub.chat.clear'), icon: 'trash' as const, onClick: () => setAsked('clear') }] : []),
    { label: t(blocked ? 'hub.chat.unblock' : 'hub.chat.block'), icon: 'block', danger: !blocked, onClick: () => void act('chatBlock', id, !blocked) },
  ];
  let note = '';
  if (blocked) note = t('hub.chat.blocked');
  else if (!full) note = t('desk.updateTheirs', { name });
  else if (!online) note = `${thread ? `${t('desk.callUnreachable', { name })} ` : ''}${t('hub.chat.later', { name })}`;
  const near = knownDevices(app.hub, app.nearby).filter((entry) => (thread ? thread.devices : [id]).includes(entry.id));
  // Calls also reach somebody who is not listed, through the Internet.
  const there = near.find((entry) => entry.online) ?? near[0];
  const callWhy = online && there?.online ? blockedWhy('call', there, app.hub?.services.can?.devices.find((d) => d.id === there.id))
    : online || app.hub?.services.net?.on ? null : blockedWhy('call', { name, type: 'phone', online: false, route: '' }, undefined, reachOf(app, there?.id ?? id));
  const byId = new Map(messages.map((message) => [message.id, message]));
  return (
    <div
      className="page"
      onDragOver={(event) => { if (event.dataTransfer.types.includes('Files')) event.preventDefault(); }}
      onDrop={(event) => {
        event.preventDefault();
        if (full && !blocked) void sendFiles(id, [...event.dataTransfer.files]);
      }}
    >
      <PageHead>
        <Avatar name={name} person={id} face={faceOf(app.hub, id)} presence={online ? 'on' : 'off'} />
        <div className="headWords">
          <h1 dir="auto">{name}</h1>
          <p className="headState"><span>{t(online ? 'hub.online' : 'hub.offline')}</span></p>
        </div>
        <div className="headEnd">
          {(thread || device?.relation === 'friend') && full && !blocked && <IconButton icon="call" label={t('desk.call', { name })} why={callWhy} onClick={() => void act('callStart', id)} />}
          <Menu label={t('hub.chat.more')} items={items} />
        </div>
      </PageHead>
      {thread?.last || messages.length ? (
        <Messages
          messages={messages}
          older={hasOlder && limit.current < MOST ? () => { limit.current += MORE; quietly('chatOpen', id, limit.current); } : undefined}
        >
          {(message, last) => (
            <Bubble
              key={`${message.out} ${message.id}`} contact={id} name={name} message={message} quoted={byId.get(message.reply ?? '')} chat={chat} last={last}
              answerable={full && !blocked} onReply={() => answer(message)} onDelete={() => setDeleting(message.id)} onPhoto={setPicture}
            />
          )}
        </Messages>
      ) : <div className="messages none"><Empty mood="calm" title={t('hub.chat.hello', { name })} /></div>}
      <div className="composerPlace">
        {note && <p className="composerNote" role="status">{note}</p>}
        <Composer key={id} id={id} name={name} blocked={blocked} full={full} devices={near} chat={chat} quote={quote} onQuoteEnd={() => answer(undefined)} />
      </div>
      {picture && <PhotoView picture={picture} onClose={() => setPicture(null)} />}
      {asked === 'calls' && thread && <CallsDialog id={id} name={name} talk={thread.talk} onClose={() => setAsked('')} />}
      {asked === 'clear' && (
        <Dialog title={t('hub.chat.clear')} confirm={t('hub.folders.delete')} danger onClose={() => setAsked('')} onConfirm={() => { setAsked(''); void act('chatClear', id); }}>
          <p>{t('hub.chat.clearConfirm')}</p>
        </Dialog>
      )}
      {deleting && (
        <Dialog
          title={t('desk.deleteMessage')} confirm={t('hub.folders.delete')} danger onClose={() => setDeleting('')}
          onConfirm={() => { setDeleting(''); void act('chatRemove', id, deleting); }}
        >
          <p>{t('desk.deleteMessageText')}</p>
        </Dialog>
      )}
    </div>
  );
}
