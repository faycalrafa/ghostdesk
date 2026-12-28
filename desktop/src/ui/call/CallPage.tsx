// The call itself: the other's screen or camera, the own camera in a corner, and what can be switched.

import { useEffect, useRef } from 'react';

import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Avatar } from '../parts/Avatar.tsx';
import { faceOf } from '../parts/Face.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { quietly } from '../act.ts';
import { useCallTime } from './CallBar.tsx';
import type { AppState } from '../../shared/api.ts';
import { Menu } from '../parts/Menu.tsx';
import type { MenuItem } from '../parts/Menu.tsx';
import { SharedScreen } from './SharedScreen.tsx';
import type { CallView } from './useCall.ts';

function Video({ track, label, className }: { track: MediaStreamTrack; label: string; className: string }) {
  const video = useRef<HTMLVideoElement>(null);
  useEffect(() => {
    const element = video.current!;
    element.srcObject = new MediaStream([track]);
    return () => { element.srcObject = null; };
  }, [track]);
  return <video ref={video} className={className} aria-label={label} autoPlay muted playsInline />;
}

export function CallPage({ app, view }: { app: AppState; view: CallView }) {
  const { go } = useNav();
  const call = view.call!;
  const time = useCallTime(call);
  const shared = call.theirs.screen ? view.theirs.screen : null;
  const picture = shared ?? (call.theirs.cam ? view.theirs.cam : null);
  const face = faceOf(app.hub, call.contact);
  const talk = call.mode !== 'screen'; // a look at an own device has no sound and no camera
  const phone = app.hub?.devices?.some((device) => device.id === call.device && device.type === 'phone') ?? false;
  const asks: MenuItem[] = call.state !== 'open' ? [] : [
    ...(talk ? [{ label: t(view.screen ? 'desk.callScreenOff' : 'desk.callShareMine'), icon: 'screenShare' as const, onClick: view.toggleScreen }] : []),
    ...(shared ? [] : [{ label: t('desk.callAskScreen', { name: view.name }), icon: 'screen' as const, onClick: () => view.ask('screen') }]),
    ...(call.got ? [] : [{ label: t('desk.callAskControl', { name: view.name }), icon: 'control' as const, onClick: () => view.ask('control') }]),
  ];
  return (
    <div className="page callPage">
      <PageHead onBack={() => go({ call: false })}>
        <Avatar name={view.name} person={call.contact} face={face} />
        <div className="headWords">
          <h1 dir="auto">{view.name}</h1>
          <p className="headState" role="status"><span>{time}</span></p>
        </div>
        {asks.length > 0 && <div className="headEnd"><Menu label={t('desk.callMore')} items={asks} /></div>}
      </PageHead>
      {(call.got || call.given) && (
        <div className="linkBar">
          <span dir="auto">{t(call.given ? 'desk.theyControl' : 'desk.youControl', { name: view.name })}</span>
          <Button onClick={() => quietly('callStop', 'control')}>{t('desk.callStop')}</Button>
        </div>
      )}
      <div className="callStage">
        {shared ? <SharedScreen app={app} device={call.device} name={view.name} track={shared} control={call.got} phone={phone} />
          : picture ? <Video className="callPicture" track={picture} label={view.name} /> : <Avatar name={view.name} person={call.contact} face={face} />}
        {view.cam && view.own && <Video className="callSelf" track={view.own} label={t('desk.callOwnCamera')} />}
      </div>
      <div className="callControls">
        {talk && <IconButton icon={view.mic ? 'mic' : 'micOff'} label={t(view.mic ? 'desk.callMicOff' : 'desk.callMicOn')} aria-pressed={!view.mic} onClick={view.toggleMic} />}
        {talk && <IconButton icon={view.cam ? 'camera' : 'cameraOff'} label={t(view.cam ? 'desk.callCamOff' : 'desk.callCamOn')} aria-pressed={view.cam} onClick={view.toggleCam} />}
        {talk && <IconButton icon="screenShare" label={t(view.screen ? 'desk.callScreenOff' : 'desk.callScreenOn')} aria-pressed={view.screen} onClick={view.toggleScreen} />}
        <Button kind="danger" icon="callEnd" onClick={() => quietly('callEnd')}>{t('desk.callEnd')}</Button>
      </div>
    </div>
  );
}
