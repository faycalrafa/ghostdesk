import { useEffect, useState } from 'react';

import type { AppState, AvMode, AvSession } from '../../shared/api.ts';
import { act } from '../act.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Ghost } from '../parts/Ghost.tsx';
import { Icon } from '../parts/Icon.tsx';
import type { IconName } from '../parts/Icon.tsx';
import { Tile } from '../parts/Row.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { avChoices, avSession, shownName } from '../web.ts';

const WORDS: Record<AvMode, { icon: IconName; title: string; hint: string }> = {
  speaker: { icon: 'sound', title: 'hub.av.speaker', hint: 'hub.av.speakerHint' },
  mic: { icon: 'mic', title: 'hub.av.mic', hint: 'hub.av.micHint' },
  camera: { icon: 'camera', title: 'hub.av.camera', hint: 'hub.av.cameraHint' },
};
const WHY: Record<string, string> = {
  unavailable: 'hub.av.unavailable', permission: 'hub.av.declined', declined: 'hub.av.declined', full: 'hub.av.full', unpaired: 'hub.av.pairFirst',
};

/** Mute, and the volume of what is heard. */
function Sound({ session, volume }: { session: AvSession; volume: boolean }) {
  const [level, setLevel] = useState(session.volume);
  useEffect(() => setLevel(session.volume), [session.volume]);
  const send = () => { if (level !== session.volume) void act('avVolume', session.channel, level); };
  return (
    <div className="soundLine">
      <IconButton
        icon={session.muted ? 'mute' : 'sound'} label={t(session.muted ? 'hub.av.unmute' : 'hub.av.mute')} aria-pressed={session.muted}
        onClick={() => void act('avMute', session.channel, !session.muted)}
      />
      {volume && (
        <input
          type="range" className="slider" min={0} max={100} value={level} aria-label={t('hub.av.volume')}
          onChange={(event) => setLevel(Number(event.target.value))} onPointerUp={send} onKeyUp={send} onBlur={send}
        />
      )}
      {volume && <span className="soundLevel">{level} %</span>}
    </div>
  );
}

function ModeCard({ mode, device, session, onDismiss }: { mode: AvMode; device: Known; session: AvSession | null; onDismiss: (channel: string) => void }) {
  const words = WORDS[mode];
  const open = session?.state === 'open';
  const opening = session?.state === 'opening';
  let note = '';
  if (opening) note = t('hub.av.allow', { name: shownName(device.name) });
  else if (session?.state === 'closed') note = t(WHY[session.why] ?? 'hub.av.ended');
  else if (open && mode === 'camera') note = t('hub.av.choose', { name: shownName(session.name) });
  function toggle(on: boolean) {
    if (on) {
      if (session) onDismiss(session.channel);
      void act('avStart', device.id, mode);
    } else if (session) void act('avStop', session.channel);
  }
  return (
    <section className={open ? 'avCard on' : 'avCard'}>
      <label className="avHead">
        <Tile icon={words.icon} large />
        <span className="rowWords">
          <span className="rowTitle">{t(words.title)}</span>
          <span className="rowText">{t(words.hint)}</span>
        </span>
        <input type="checkbox" role="switch" className="switch" checked={open || opening} onChange={(event) => toggle(event.target.checked)} />
      </label>
      {note && (
        <p className={session?.state === 'closed' ? 'avNote warn' : 'avNote'} role="status">
          {opening && <Ghost mood="listening" small />}
          <span>{note}</span>
        </p>
      )}
      {open && (
        <div className="avControls">
          <Sound session={session} volume={mode === 'speaker'} />
          {mode === 'speaker' && (
            <label className="avLine">
              <span>{t('hub.av.all')}</span>
              <input type="checkbox" role="switch" className="switch" checked={session.all} onChange={(event) => void act('avAll', session.channel, event.target.checked)} />
            </label>
          )}
          {mode === 'camera' && (
            <div className="avLine">
              <Button icon="refresh" onClick={() => void act('avCamera', session.channel, session.facing === 'front' ? 'back' : 'front', session.torch)}>
                {t(session.facing === 'front' ? 'hub.av.useBack' : 'hub.av.useFront')}
              </Button>
              <Button aria-pressed={session.torch} kind={session.torch ? 'primary' : 'plain'} onClick={() => void act('avCamera', session.channel, session.facing, !session.torch)}>
                {t('hub.av.torch')}
              </Button>
            </div>
          )}
        </div>
      )}
    </section>
  );
}

export function SoundPage({ app, device }: { app: AppState; device: Known }) {
  const { go } = useNav();
  const [seen, setSeen] = useState<Set<string>>(new Set()); // ended sessions whose reason was put away
  const service = app.hub?.services.av;
  const sessions = service?.sessions ?? [];
  const { modes, reason } = avChoices(device, sessions);
  const playing = (service?.playing ?? []).filter((session) => session.id === device.id);
  const name = shownName(device.name);
  return (
    <div className="page">
      <PageTitle title={t('hub.av.title')} text={name} onBack={() => go({ view: 'home' })} />
      <div className="pageBody">
        {playing.map((session) => (
          <section key={session.channel} className="avCard on">
            <div className="avHead">
              <Tile icon="sound" large />
              <span className="rowWords"><span className="rowTitle">{t('hub.av.playing', { name: shownName(session.name) })}</span></span>
              <Button kind="danger" onClick={() => void act('avStop', session.channel)}>{t('hub.av.stop')}</Button>
            </div>
            <div className="avControls"><Sound session={session} volume /></div>
          </section>
        ))}
        {modes.map((mode) => (
          <ModeCard
            key={mode} mode={mode} device={device} session={avSession(sessions, device.id, mode, seen)}
            onDismiss={(channel) => setSeen((was) => new Set(was).add(channel))}
          />
        ))}
        {reason && (modes.length || playing.length ? <p className="avReason"><Icon name="info" size={18} /><span>{t(reason)}</span></p> : <Empty mood="sleep" title={t(reason)} />)}
      </div>
    </div>
  );
}
