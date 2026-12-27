// The call itself: the other's screen or camera, the own camera in a corner, and what can be switched.

import { useEffect, useRef } from 'react';

import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Avatar } from '../parts/Avatar.tsx';
import { Button, IconButton } from '../parts/Button.tsx';
import { PageHead } from '../shell/Layout.tsx';
import { quietly } from '../act.ts';
import { useCallTime } from './CallBar.tsx';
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

export function CallPage({ view }: { view: CallView }) {
  const { go } = useNav();
  const call = view.call!;
  const time = useCallTime(call);
  const picture = call.theirs.screen ? view.theirs.screen : call.theirs.cam ? view.theirs.cam : null;
  return (
    <div className="page callPage">
      <PageHead onBack={() => go({ call: false })}>
        <Avatar name={view.name} />
        <div className="headWords">
          <h1 dir="auto">{view.name}</h1>
          <p className="headState" role="status"><span>{time}</span></p>
        </div>
      </PageHead>
      <div className="callStage">
        {picture ? <Video className="callPicture" track={picture} label={view.name} /> : <Avatar name={view.name} />}
        {view.cam && view.own && <Video className="callSelf" track={view.own} label={t('desk.callOwnCamera')} />}
      </div>
      <div className="callControls">
        <IconButton icon={view.mic ? 'mic' : 'micOff'} label={t(view.mic ? 'desk.callMicOff' : 'desk.callMicOn')} aria-pressed={!view.mic} onClick={view.toggleMic} />
        <IconButton icon={view.cam ? 'camera' : 'cameraOff'} label={t(view.cam ? 'desk.callCamOff' : 'desk.callCamOn')} aria-pressed={view.cam} onClick={view.toggleCam} />
        <IconButton icon="screenShare" label={t(view.screen ? 'desk.callScreenOff' : 'desk.callScreenOn')} aria-pressed={view.screen} onClick={view.toggleScreen} />
        <Button kind="danger" icon="callEnd" onClick={() => quietly('callEnd')}>{t('desk.callEnd')}</Button>
      </div>
    </div>
  );
}
