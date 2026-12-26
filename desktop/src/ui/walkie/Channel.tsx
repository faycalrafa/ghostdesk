import { useEffect, useRef, useState } from 'react';
import type { CSSProperties } from 'react';

import type { Member, Walkie } from '../../shared/api.ts';
import { act } from '../act.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Icon } from '../parts/Icon.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { radioState, shownName, timeLeft } from '../web.ts';
import { InviteDialog } from './InviteDialog.tsx';
import { initials } from './inviteRows.ts';
import { useTalk } from './useTalk.ts';

/** The seconds a talk may still last, counted from its first picture. */
function useSecondsLeft(onAir: boolean): number {
  const since = useRef(0);
  const [, tick] = useState(0);
  useEffect(() => {
    if (!onAir) return undefined;
    const timer = setInterval(() => tick((n) => n + 1), 500);
    return () => clearInterval(timer);
  }, [onAir]);
  if (!onAir) since.current = 0;
  else since.current ||= performance.now();
  return onAir ? timeLeft(since.current, performance.now()) : 0;
}

function MemberSign({ member, speaking, level, owner }: { member: Member; speaking: boolean; level: number; owner: boolean }) {
  const name = shownName(member.callsign);
  return (
    <li className={speaking ? 'member speaking' : 'member'} style={{ '--level': level / 100 } as CSSProperties}>
      <span className="memberSign" aria-hidden="true">{initials(member.callsign)}</span>
      <span className="memberName" dir="auto">{member.you ? t('desk.youName') : name}</span>
      {owner && !member.you && <IconButton icon="close" size={14} className="kick" label={t('desk.kick', { name })} onClick={() => void act('walkieKick', member.n)} />}
    </li>
  );
}

export function ChannelPage({ walkie, devices }: { walkie: Walkie; devices: Known[] }) {
  const { go, wide } = useNav();
  const { held, key, press, release, has } = useTalk();
  const [inviting, setInviting] = useState(false);
  const radio = radioState(walkie, held);
  const channel = walkie.channel!;
  const name = shownName(channel.name);
  const onAir = radio.key === 'air';
  const seconds = useSecondsLeft(onAir);
  const leave = <Button kind="danger" size="large" icon="leave" onClick={() => void act('walkieLeave').then(() => go({ opened: false }))}>{t('hub.walkie.leave')}</Button>;
  const back = wide ? {} : { onBack: () => go({ opened: false }) };

  if (radio.view === 'joining') {
    return (
      <div className="page">
        <PageTitle title={name} text={t('hub.walkie.joining')} {...back} />
        <Empty mood="listening" title={t('hub.walkie.joining')}>{leave}</Empty>
      </div>
    );
  }
  const members = radio.members ?? [];
  const words = t(`hub.walkie.${radio.key}`, { callsign: shownName(radio.speaker) });
  const level = onAir || radio.key === 'receiving' || radio.key === 'busy' ? radio.level ?? 0 : 0;
  return (
    <div className="page walkiePage">
      <PageTitle title={name} text={t('hub.walkie.count', { count: members.length })} {...back} />
      <ul className="members" aria-label={t('hub.walkie.members')}>
        {members.map((member) => <MemberSign key={member.n} member={member} speaking={channel.floor === member.n} level={level} owner={channel.owner} />)}
      </ul>
      <div className="talkArea">
        <button
          ref={key} type="button" className="talkKey" data-state={radio.key} aria-pressed={held} style={{ '--level': level / 100 } as CSSProperties}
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
          <Icon name="mic" size={44} />
          <span>{onAir ? t('hub.walkie.left', { seconds }) : t('hub.walkie.key')}</span>
        </button>
        <p className="talkState" role="status" data-state={radio.key}>{words}</p>
      </div>
      <footer className="walkieFoot">
        <Button kind="primary" size="large" icon="friend" onClick={() => setInviting(true)}>{t('hub.walkie.invite')}</Button>
        {leave}
      </footer>
      {inviting && <InviteDialog channel={name} members={members} devices={devices} onClose={() => setInviting(false)} />}
    </div>
  );
}
