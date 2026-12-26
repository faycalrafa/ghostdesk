import { useState } from 'react';

import type { AppState, Cast, Receiver } from '../../shared/api.ts';
import { act } from '../act.ts';
import { bridge } from '../bridge.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Ghost } from '../parts/Ghost.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { castChoices, castState, castWhyKey, shownName, timeText } from '../web.ts';
import { useClock } from './useClock.ts';

const MOST = 5;
const STATES = ['opening', 'waiting', 'loading', 'playing', 'paused', 'ended', 'lost'];

function ReceiverRow({ receiver }: { receiver: Receiver }) {
  const about = [STATES.includes(receiver.state) && t(`hub.cast.state.${receiver.state}`), receiver.error].filter(Boolean).join(' · ');
  return (
    <Row
      icon="cast" title={shownName(receiver.name)} text={about}
      end={receiver.state !== 'closed' && <Button onClick={() => void act('castDrop', receiver.id)}>{t('hub.cast.remove')}</Button>}
    />
  );
}

function Player({ cast, device, choices }: { cast: Cast; device: Known; choices: Known[] }) {
  const shown = castState(cast);
  const now = useClock(cast);
  const [seeking, setSeeking] = useState<number | null>(null);
  const casting = shown.phase === 'casting';
  const more = choices.filter((entry) => !shown.receivers.some((receiver) => receiver.id === entry.id && receiver.state !== 'closed'));
  const seek = (to: number) => void act('castCommand', 'seek', Math.max(0, Math.round(to)));
  const settle = () => {
    if (seeking !== null) seek(seeking);
    setSeeking(null);
  };
  const at = seeking ?? now;
  return (
    <>
      <section className="player">
        <Ghost mood={casting ? 'casting' : 'working'} />
        <h2 dir="auto">{shown.title || t('hub.cast.state.opening')}</h2>
        {casting && !shown.live && shown.dur > 0 && (
          <div className="seekLine">
            <span>{timeText(at)}</span>
            <input
              type="range" className="slider" min={0} max={shown.dur} value={at} aria-label={t('hub.cast.seek')} aria-valuetext={timeText(at)}
              onChange={(event) => setSeeking(Number(event.target.value))} onPointerUp={settle} onKeyUp={settle} onBlur={settle}
            />
            <span>{timeText(shown.dur)}</span>
          </div>
        )}
        {casting && (
          <div className="playerButtons">
            {!shown.live && <Button kind="quiet" onClick={() => seek(now - 10_000)}>{t('hub.cast.back10')}</Button>}
            <button
              type="button" className="playButton" aria-label={t(shown.playing ? 'hub.cast.pause' : 'hub.cast.play')} title={t(shown.playing ? 'hub.cast.pause' : 'hub.cast.play')}
              onClick={() => void act('castCommand', shown.playing ? 'pause' : 'play')}
            >
              <Icon name={shown.playing ? 'pause' : 'play'} size={26} />
            </button>
            {!shown.live && <Button kind="quiet" onClick={() => seek(now + 10_000)}>{t('hub.cast.forward10')}</Button>}
          </div>
        )}
        <Button kind="danger" icon="stop" onClick={() => void act('castStop')}>{t('hub.cast.stop')}</Button>
      </section>
      {shown.receivers.length > 0 && <Card title={t('hub.cast.devices')}>{shown.receivers.map((receiver) => <ReceiverRow key={receiver.id} receiver={receiver} />)}</Card>}
      {casting && more.length > 0 && (
        <Card title={t('desk.castAlso')}>
          {[...more].sort((a, b) => Number(b.id === device.id) - Number(a.id === device.id)).map((entry) => (
            <Row key={entry.id} icon={deviceIcon(entry)} title={shownName(entry.name)} end={<Button icon="plus" onClick={() => void act('castAdd', entry.id)}>{t('desk.add')}</Button>} />
          ))}
        </Card>
      )}
    </>
  );
}

function Chooser({ device, choices, problem }: { device: Known; choices: Known[]; problem: string }) {
  const [what, setWhat] = useState('');
  const [ticked, setTicked] = useState<string[]>([device.id]);
  const chosen = choices.filter((entry) => ticked.includes(entry.id)).map((entry) => entry.id);
  const file = what.startsWith('/') ? what.split('/').pop() ?? '' : '';
  const toggle = (id: string) => setTicked(chosen.includes(id) ? chosen.filter((entry) => entry !== id) : [...chosen, id]);
  const pick = async () => {
    const [path] = await bridge().pickFiles();
    if (path) setWhat(path);
  };
  return (
    <form className="castForm" onSubmit={(event) => { event.preventDefault(); void act('castStart', chosen, what.trim()); }}>
      {problem && <p className="castProblem" role="status"><Icon name="warning" size={18} /><span>{problem}</span></p>}
      <button type="button" className={file ? 'castSource chosen' : 'castSource'} onClick={() => void pick()}>
        <Icon name="file" size={26} />
        <span className="rowWords">
          <span className="rowTitle" dir="auto">{file || t('hub.cast.choose')}</span>
          <span className="rowText">{t(file ? 'desk.castOther' : 'desk.castKinds')}</span>
        </span>
      </button>
      <label className="field">
        <span className="fieldLabel">{t('hub.cast.link')}</span>
        <span className="inputBox">
          <input className="input" dir="ltr" autoComplete="off" spellCheck={false} placeholder="https://" value={what} onChange={(event) => setWhat(event.target.value)} />
          {what && <IconButton icon="close" size={16} label={t('hub.cast.remove')} onClick={() => setWhat('')} />}
        </span>
      </label>
      <fieldset className="chips">
        <legend className="fieldLabel">{t('hub.cast.devices')}</legend>
        {choices.map((entry) => {
          const on = chosen.includes(entry.id);
          return (
            <button key={entry.id} type="button" role="switch" aria-checked={on} className={on ? 'chip on' : 'chip'} disabled={!on && chosen.length >= MOST} onClick={() => toggle(entry.id)}>
              <Icon name={on ? 'check' : deviceIcon(entry)} size={18} />
              <span dir="auto">{shownName(entry.name)}</span>
            </button>
          );
        })}
        {chosen.length >= MOST && choices.length > MOST && <p className="groupNote">{t('hub.cast.why.full')}</p>}
      </fieldset>
      <button type="submit" className="button primary large" disabled={!what.trim() || !chosen.length}><Icon name="cast" /><span className="buttonText">{t('hub.cast.cast')}</span></button>
    </form>
  );
}

export function CastPage({ app, devices, device }: { app: AppState; devices: Known[]; device: Known }) {
  const { go } = useNav();
  const cast = app.hub?.services.cast;
  if (!cast) return null;
  const shown = castState(cast);
  const busy = shown.phase === 'opening' || shown.phase === 'casting';
  const choices = castChoices(devices);
  const why = castWhyKey(cast.why);
  const problem = shown.phase === 'failed' ? cast.error || (why ? t(why) : t('hub.failed')) : '';
  return (
    <div className="page">
      <PageTitle title={t('hub.cast.title')} text={shownName(device.name)} onBack={() => go({ view: 'home' })} />
      <div className="pageBody">
        {shown.here.length > 0 && (
          <Card title={t('hub.cast.here')}>
            {shown.here.map((entry) => (
              <Row
                key={entry.channel} icon="play" title={entry.title} text={shownName(entry.name)}
                end={<Button kind="danger" onClick={() => void act('castStop', entry.channel)}>{t('hub.cast.stop')}</Button>}
              />
            ))}
          </Card>
        )}
        {busy ? <Player cast={cast} device={device} choices={choices} /> : <Chooser device={device} choices={choices} problem={problem} />}
      </div>
    </div>
  );
}
