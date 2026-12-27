// One message, drawn by its kind.

import { useRef, useState } from 'react';
import type { FocusEvent, PointerEvent } from 'react';

import type { Chat, ChatMessage } from '../../shared/api.ts';
import { act, copy } from '../act.ts';
import { time } from '../format.ts';
import { t } from '../i18n.ts';
import { IconButton } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Menu } from '../parts/Menu.tsx';
import type { MenuItem } from '../parts/Menu.tsx';
import { Popover } from '../parts/Popover.tsx';
import { linkParts, onlyEmoji, tickOf } from '../web.ts';
import { askText, isPicture, summary } from './ChatList.tsx';
import { FileRow, Photo, VoiceRow } from './Media.tsx';
import type { Opened } from './Media.tsx';

export const REACTIONS = ['👍', '❤️', '😂', '😮', '😢', '🙏'];

const TICKS = {
  waiting: ['clock', 'hub.chat.waiting'], held: ['tick', 'desk.held'], delivered: ['ticks', 'hub.chat.delivered'], seen: ['ticks', 'desk.read'],
} as const;

/** "You" or the other one, as the writer of a quoted message. */
export const writer = (message: ChatMessage, name: string): string => (message.out ? t('desk.you').replace(/\s*[:：]\s*$/, '') : name);

export function Quote({ message, name }: { message: ChatMessage | undefined; name: string }) {
  return (
    <span className="quote">
      {message && <strong dir="auto">{writer(message, name)}</strong>}
      <span dir="auto">{message && !message.gone ? summary(message, name).text : '…'}</span>
    </span>
  );
}

/** The line of a call, in the words of this window. */
export function callText(message: ChatMessage): string {
  if (message.ms) return t('desk.callLine', { min: Math.ceil(message.ms / 60_000) });
  if (message.out) return t('desk.callNoAnswer');
  return t(message.why === 'declined' ? 'desk.callDeclined' : 'desk.callMissed');
}

/** The text of a message. A web address is opened by its number: the main process knows the address itself. */
function Words({ message }: { message: ChatMessage }) {
  let link = -1;
  return linkParts(message.text).map((part, i) => {
    if (!part.href) return part.text;
    link += 1;
    const index = link;
    return <button key={i} type="button" className="link" title={part.href} onClick={() => void act('openLink', message.id, index)}>{part.text}</button>;
  });
}

function Meta({ message }: { message: ChatMessage }) {
  const tick = message.kind === 'call' ? null : tickOf(message); // a call is not sent
  return (
    <span className="meta">
      <time>{time(message.at)}</time>
      {tick && (
        <span className={`tickMark ${tick}`} role="img" aria-label={t(TICKS[tick][1])} title={t(TICKS[tick][1])}>
          <Icon name={TICKS[tick][0]} size={14} />
        </span>
      )}
    </span>
  );
}

interface BubbleProps {
  contact: string; name: string; message: ChatMessage; quoted: ChatMessage | undefined; chat: Chat; last: boolean;
  /** Whether reactions and replies can be sent. */
  answerable: boolean;
  onReply: () => void; onDelete: () => void; onPhoto: (picture: Opened) => void;
}

export function Bubble({ contact, name, message, quoted, chat, last, answerable, onReply, onDelete, onPhoto }: BubbleProps) {
  const [reacting, setReacting] = useState(false);
  const tools = useRef<HTMLDivElement>(null);
  if (message.kind === 'ask') return <p className="messageDay askLine">{askText(message, name)}</p>;
  const { file, kind, out, text } = message;
  const picture = isPicture(message);
  const call = kind === 'call';
  const big = !kind && !message.reply && onlyEmoji(text);
  const reactions = [message.theirs, message.mine].filter(Boolean);
  const react = (emoji: string) => {
    setReacting(false);
    void act('chatReact', contact, message.id, emoji === message.mine ? '' : emoji);
  };
  const items: MenuItem[] = [
    ...(answerable && !call ? [{ label: t('desk.reply'), icon: 'reply' as const, onClick: onReply }] : []),
    ...(text && !call ? [{ label: t('desk.copy'), icon: 'copy' as const, onClick: () => void copy(text) }] : []),
    ...(file?.here && !file.saved && !out ? [{ label: t('hub.folders.save'), icon: 'save' as const, onClick: () => void act('chatSave', contact, message.id) }] : []),
    { label: t('hub.folders.delete'), icon: 'trash', danger: true, onClick: onDelete },
  ];
  // A box that opens near an edge of the list opens to the other side.
  const turn = (event: PointerEvent | FocusEvent) => {
    const own = tools.current;
    const list = event.currentTarget.closest('.messages');
    if (!own || !list) return;
    const at = own.getBoundingClientRect();
    const all = list.getBoundingClientRect();
    own.toggleAttribute('data-up', at.top - all.top > all.height / 2);
    own.toggleAttribute('data-start', at.right - all.left < 280);
  };
  const className = ['bubble', out && 'out', last && 'last', big && 'big', picture && 'withPhoto', reactions.length > 0 && 'reacted'].filter(Boolean).join(' ');
  return (
    <div
      className={className} onPointerEnter={turn} onFocus={turn}
      onContextMenu={(event) => {
        event.preventDefault();
        turn(event as unknown as PointerEvent);
        const more = tools.current?.querySelector<HTMLButtonElement>(':scope > .menuPlace:last-child > button');
        if (more?.getAttribute('aria-expanded') === 'false') more.click();
      }}
    >
      <div className="bubbleBox">
        {message.reply && <Quote message={quoted} name={name} />}
        {picture && <Photo contact={contact} message={message} onOpen={onPhoto} />}
        {kind === 'voice' && file && <VoiceRow contact={contact} message={message} chat={chat} />}
        {kind === 'file' && !picture && file && <FileRow contact={contact} message={message} chat={chat} name={name} />}
        <p className={text ? 'bubbleText selectable' : 'bubbleText alone'} dir="auto">
          {call ? <span className="callWords"><Icon name="call" size={18} />{callText(message)}</span> : <Words message={message} />}
          <Meta message={message} />
        </p>
        {reactions.length > 0 && <span className="reactions">{reactions.join(' ')}</span>}
      </div>
      <div ref={tools} className={reacting ? 'bubbleTools open' : 'bubbleTools'}>
        {answerable && !call && (
          <div className="menuPlace">
            <IconButton icon="smile" size={18} label={t('desk.react')} aria-haspopup="menu" aria-expanded={reacting} onClick={() => setReacting(!reacting)} />
            {reacting && (
              <Popover label={t('desk.react')} className="reactChoices" columns={REACTIONS.length} onClose={() => setReacting(false)}>
                {REACTIONS.map((emoji) => (
                  <button key={emoji} type="button" role="menuitemcheckbox" aria-checked={emoji === message.mine} className="emojiKey" onClick={() => react(emoji)}>{emoji}</button>
                ))}
              </Popover>
            )}
          </div>
        )}
        <Menu label={t('hub.chat.more')} items={items} />
      </div>
    </div>
  );
}
