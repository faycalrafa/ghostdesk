import { useEffect, useLayoutEffect, useRef, useState } from 'react';

import type { AppState, ChatMessage } from '../../shared/api.ts';
import { act, quietly } from '../act.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import { fullDay, time } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Dialog } from '../parts/Dialog.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Menu } from '../parts/Menu.tsx';
import type { MenuItem } from '../parts/Menu.tsx';
import { Tile } from '../parts/Row.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { COUNT_FROM, TEXT_MAX, groupByDay, linkParts, shownName } from '../web.ts';
import type { ChatEntry } from './ChatList.tsx';

const drafts = new Map<string, string>(); // for as long as the window lives
const AT_BOTTOM_PX = 24;

/** The text of a message. A web address is opened by its number: the main process knows the address itself. */
function Words({ message }: { message: ChatMessage }) {
  let link = -1;
  return (
    <p className="bubbleText selectable" dir="auto">
      {linkParts(message.text).map((part, i) => {
        if (!part.href) return part.text;
        link += 1;
        const index = link;
        return <button key={i} type="button" className="link" title={part.href} onClick={() => void act('openLink', message.id, index)}>{part.text}</button>;
      })}
    </p>
  );
}

function Messages({ messages }: { messages: ChatMessage[] }) {
  const log = useRef<HTMLDivElement>(null);
  const follow = useRef(true);
  useLayoutEffect(() => {
    if (follow.current && log.current) log.current.scrollTop = log.current.scrollHeight;
  }, [messages]);
  return (
    <div
      ref={log} className="messages" role="log" tabIndex={0} aria-label={t('hub.chat.title')}
      onScroll={({ currentTarget: el }) => { follow.current = el.scrollHeight - el.scrollTop - el.clientHeight < AT_BOTTOM_PX; }}
    >
      {groupByDay(messages).map((group) => (
        <section key={group.day}>
          <h2 className="messageDay">{fullDay(group.at)}</h2>
          {group.messages.map((message, i) => {
            const next = group.messages[i + 1];
            const last = !next || next.out !== message.out || next.at - message.at > 300_000;
            const waiting = message.out && message.state !== 'delivered';
            return (
              <div key={`${message.out} ${message.id}`} className={`bubble${message.out ? ' out' : ''}${last ? ' last' : ''}`}>
                <Words message={message} />
                {(last || waiting) && (
                  <small>{[time(message.at), message.out && t(waiting ? 'hub.chat.waiting' : 'hub.chat.delivered')].filter(Boolean).join(' · ')}</small>
                )}
              </div>
            );
          })}
        </section>
      ))}
    </div>
  );
}

function Composer({ id, blocked }: { id: string; blocked: boolean }) {
  const [text, setText] = useState(() => drafts.get(id) ?? '');
  const [sending, setSending] = useState(false);
  const field = useRef<HTMLTextAreaElement>(null);
  const length = [...text].length;
  const ready = Boolean(text.trim()) && length <= TEXT_MAX && !blocked && !sending;
  useEffect(() => { drafts.set(id, text); }, [id, text]);
  useEffect(() => { if (window.matchMedia('(min-width: 720px)').matches) field.current?.focus(); }, []);
  async function send() {
    if (!ready) return;
    setSending(true);
    if (await act('chatSend', id, text)) setText((now) => (now === text ? '' : now));
    setSending(false);
    field.current?.focus();
  }
  return (
    <form className="composer" onSubmit={(event) => { event.preventDefault(); void send(); }}>
      <textarea
        ref={field} className="composerField" rows={1} value={text} disabled={blocked} placeholder={t('hub.chat.placeholder')} aria-label={t('hub.chat.placeholder')}
        onChange={(event) => setText(event.target.value)}
        onKeyDown={(event) => {
          if (event.key !== 'Enter' || event.shiftKey || event.nativeEvent.isComposing) return;
          event.preventDefault();
          void send();
        }}
      />
      {length >= COUNT_FROM && <span className={length > TEXT_MAX ? 'composerCount over' : 'composerCount'}>{t('hub.chat.count', { count: length, max: TEXT_MAX })}</span>}
      <button type="submit" className="composerSend" aria-label={t('hub.chat.send')} title={t('hub.chat.send')} disabled={!ready}><Icon name="arrowUp" size={18} /></button>
    </form>
  );
}

export function ThreadPage({ app, entry }: { app: AppState; entry: ChatEntry }) {
  const { go } = useNav();
  const [clearing, setClearing] = useState(false);
  const { id, device, thread } = entry;
  const name = shownName(entry.name);
  const blocked = Boolean(thread?.blocked);
  const open = app.hub?.services.chat?.open;
  const loaded = open?.id === id;
  const kept = useRef<ChatMessage[]>([]);
  if (loaded) kept.current = open.messages; // another window may take the thread: keep what is here

  // The host is told which thread is in front of the user, so that its messages count as read.
  useEffect(() => {
    const tell = () => quietly('chatOpen', document.hidden ? '' : id);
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
  useEffect(() => { if (forgotten && !document.hidden) quietly('chatOpen', id); }, [forgotten, id]); // GhostDesk was restarted

  const more: MenuItem[] = [
    ...(device ? [{ label: t('desk.showDevice'), icon: 'devices' as const, onClick: () => go({ tab: 'devices', device: id }) }] : []),
    ...(thread?.last ? [{ label: t('hub.chat.clear'), icon: 'trash' as const, onClick: () => setClearing(true) }] : []),
    { label: t(blocked ? 'hub.chat.unblock' : 'hub.chat.block'), icon: 'block', danger: !blocked, onClick: () => void act('chatBlock', id, !blocked) },
  ];
  const note = blocked ? t('hub.chat.blocked') : device?.online ? '' : t('hub.chat.later', { name });
  return (
    <div className="page">
      <PageHead>
        <Tile icon={deviceIcon(device ?? { type: 'phone' })} presence={device?.online ? 'on' : 'off'} />
        <div className="headWords">
          <h1 dir="auto">{name}</h1>
          <p className="headState"><span>{t(device?.online ? 'hub.online' : 'hub.offline')}</span></p>
        </div>
        <div className="headEnd">
          <Menu label={t('hub.chat.more')} items={more} />
        </div>
      </PageHead>
      {thread?.last || kept.current.length ? <Messages messages={kept.current} /> : <div className="messages none"><Empty mood="calm" title={t('hub.chat.hello', { name })} /></div>}
      <div className="composerPlace">
        {note && <p className="composerNote" role="status">{note}</p>}
        <Composer key={id} id={id} blocked={blocked} />
      </div>
      {clearing && (
        <Dialog
          title={t('hub.chat.clear')} confirm={t('hub.folders.delete')} danger onClose={() => setClearing(false)}
          onConfirm={() => {
            setClearing(false);
            void act('chatClear', id);
          }}
        >
          <p>{t('hub.chat.clearConfirm')}</p>
        </Dialog>
      )}
    </div>
  );
}
