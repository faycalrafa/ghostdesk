// A live talk with one contact: the strip above its composer, and the line that leads back to it.

import { useRef, useState } from 'react';
import type { ReactNode } from 'react';

import type { Walkie, WalkieChannel } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { useTalk } from '../walkie/useTalk.ts';
import { radioState, shownName } from '../web.ts';

export type Phase = 'asking' | 'ready' | 'air' | 'hearing';

/** Where a talk stands. It runs whether or not the walkie-talkie is switched on. */
export function talkPhase(walkie: Walkie, held: boolean): Phase {
  const channel = walkie.channel!;
  if (channel.joining || (channel.owner && channel.members.length < 2)) return 'asking';
  const { key } = radioState({ ...walkie, on: true }, held);
  if (key === 'air') return 'air';
  return key === 'receiving' || key === 'busy' ? 'hearing' : 'ready';
}

/** What stands there once the talk is over, by why the other side ended it. */
export function endedText(note: string, name: string): string {
  if (note === 'declined' || note === 'permission') return t('hub.walkie.declined');
  return note === 'off' ? t('desk.talkOffThere', { name }) : t('desk.ended');
}

const WORDS: Record<Phase, string> = { asking: 'desk.askingTalk', ready: 'desk.talkLive', air: 'desk.canHear', hearing: 'desk.isTalking' };

interface StripProps { words: string; air?: boolean; level?: number; onClose: () => void; children?: ReactNode }

function Strip({ words, air = false, level, onClose, children }: StripProps) {
  return (
    <section className="talkStrip" aria-label={t('desk.talkLive')}>
      <p className={air ? 'talkWords warn' : 'talkWords'} role="status" dir="auto">{words}</p>
      {level !== undefined && <progress className="progress" max={100} value={level} aria-hidden="true" />}
      {children}
      <IconButton icon="close" label={t('desk.end')} onClick={onClose} />
    </section>
  );
}

export function LiveStrip({ name, online, walkie, onEnd }: { name: string; online: boolean; walkie: Walkie; onEnd: () => void }) {
  const { held, key, press, release, has } = useTalk(true);
  const phase = talkPhase(walkie, held);
  const level = phase === 'air' || phase === 'hearing' ? Math.min(100, Math.max(0, walkie.channel!.level)) : 0;
  return (
    <Strip words={online ? t(WORDS[phase], { name }) : t('hub.offline')} air={online && phase === 'air'} level={level} onClose={onEnd}>
      <Button
        ref={key} size="large" icon="mic" aria-pressed={held} disabled={!online || phase === 'asking'}
        onPointerDown={(event) => {
          if (event.button !== 0) return;
          event.currentTarget.setPointerCapture(event.pointerId);
          press('pointer');
        }}
        onPointerUp={() => release('pointer')} onPointerCancel={() => release('pointer')} onLostPointerCapture={() => release('pointer')}
        onContextMenu={(event) => event.preventDefault()}
        onClick={(event) => { // a screen reader only clicks: the first starts the talk, the next ends it
          if (event.detail !== 0) return;
          if (has('click')) release('click');
          else press('click');
        }}
      >
        {t('desk.holdToTalk')}
      </Button>
    </Strip>
  );
}

/** Stands while a talk with this contact runs, and says that it ended when the other side ended it. */
export function TalkStrip({ id, name, online, walkie }: { id: string; name: string; online: boolean; walkie: Walkie | undefined }) {
  const channel: WalkieChannel | null = walkie?.channel?.direct === id ? walkie.channel : null;
  const [ran, setRan] = useState('');
  const mine = useRef(''); // the talk that was ended here
  if (channel && ran !== channel.id) setRan(channel.id);
  if (channel) {
    return <LiveStrip name={name} online={online} walkie={walkie!} onEnd={() => { mine.current = channel.id; void act('walkieLeave'); }} />;
  }
  if (!ran || ran === mine.current) return null;
  return <Strip words={endedText(walkie?.note ?? '', name)} onClose={() => setRan('')} />;
}

export function TalkLine({ id, name }: { id: string; name: string | undefined }) {
  const { go } = useNav();
  return (
    <div className="linkBar">
      <Icon name="radio" size={18} />
      <span dir="auto">{[t('desk.talkLive'), name && shownName(name)].filter(Boolean).join(' · ')}</span>
      <Button onClick={() => go({ tab: 'chats', chat: id })}>{t('hub.back')}</Button>
    </div>
  );
}
