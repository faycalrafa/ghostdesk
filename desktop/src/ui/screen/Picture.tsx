import { useCallback, useEffect, useRef, useState } from 'react';
import type { PointerEvent } from 'react';

import type { AppState } from '../../shared/api.ts';
import { act, quietly, say } from '../act.ts';
import { bridge } from '../bridge.ts';
import type { Known } from '../devices/deviceModel.ts';
import { size, time } from '../format.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button, IconButton } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';
import { PageTitle } from '../shell/Layout.tsx';
import { shownName } from '../web.ts';
import { FIT, bounded, fitted, pictureName, pictureWhy, zoomedAt } from './zoom.ts';
import type { Size, View } from './zoom.ts';

const STEP = 1.5;

interface Shown { channel: string; bytes: Uint8Array; url: string; at: Date; size: Size }

// A device whose picture is on its way is not asked twice: a page that comes back gets the same channel. So only
// the latest visit to a device gives a channel back that arrives after the page was left.
const visits = new Map<string, number>();

/** Asks for a picture on entry and again with `again`. The bytes live in this page only. */
function usePicture(app: AppState, device: string) {
  const [channel, setChannel] = useState('');
  const [asking, setAsking] = useState(true);
  const [shown, setShown] = useState<Shown | null>(null);
  const [failed, setFailed] = useState('');
  const shot = app.hub?.services.screen?.shots.find((entry) => (channel ? entry.channel === channel : entry.id === device));
  const current = useRef('');
  const visit = useRef(0); // 0 once the page is left
  const seen = useRef('');

  const again = useCallback(async () => {
    if (current.current) quietly('screenDrop', current.current);
    current.current = '';
    setChannel('');
    setFailed('');
    setAsking(true);
    const mine = visit.current;
    const answer = await act('screenShoot', device);
    if (!visit.current) {
      if (answer && visits.get(device) === mine) quietly('screenDrop', answer.channel);
      return;
    }
    if (!answer) {
      setAsking(false);
      setFailed('other');
      return;
    }
    current.current = answer.channel;
    setChannel(answer.channel);
  }, [device]);

  useEffect(() => {
    visit.current = (visits.get(device) ?? 0) + 1;
    visits.set(device, visit.current);
    void again();
    return () => {
      visit.current = 0;
      if (current.current) quietly('screenDrop', current.current);
    };
  }, [again, device]);

  const state = channel ? shot?.state : undefined;
  const why = shot?.why ?? '';
  const [width, height] = [shot?.width ?? 0, shot?.height ?? 0];
  useEffect(() => {
    if (state === 'failed') {
      setAsking(false);
      setFailed(why || 'other');
    }
    if (state !== 'ready') return undefined;
    let left = false;
    bridge().picture(channel).then((bytes) => {
      if (left) return;
      const url = URL.createObjectURL(new Blob([new Uint8Array(bytes)], { type: 'image/png' }));
      setShown({ channel, bytes, url, at: new Date(), size: { width, height } });
      setAsking(false);
    }, () => {
      if (left) return;
      setAsking(false);
      setFailed('other');
    });
    return () => { left = true; };
  }, [state, why, channel, width, height]);
  useEffect(() => { // the host forgot it before it was here: ended elsewhere, or the host started again
    if (state) seen.current = channel;
    else if (asking && channel && seen.current === channel) {
      setAsking(false);
      setFailed('other');
    }
  }, [state, channel, asking]);
  // The address of a picture is given back as soon as another takes its place, and on leaving.
  useEffect(() => () => { if (shown) URL.revokeObjectURL(shown.url); }, [shown]);
  return { asking, shown, failed, shot: channel ? shot : undefined, again };
}

function ZoomPicture({ picture, name }: { picture: Shown; name: string }) {
  const frame = useRef<HTMLDivElement>(null);
  const [room, setRoom] = useState<Size>({ width: 0, height: 0 });
  const [view, setView] = useState<View>(FIT);
  const drag = useRef<{ x: number; y: number } | null>(null);

  useEffect(() => {
    const element = frame.current!;
    const measure = new ResizeObserver(() => setRoom({ width: element.clientWidth, height: element.clientHeight }));
    measure.observe(element);
    return () => measure.disconnect();
  }, []);
  useEffect(() => setView((was) => bounded(was, picture.size, room)), [picture.size, room]);
  useEffect(() => { // not passive: the wheel belongs to the picture
    const element = frame.current!;
    const wheel = (event: WheelEvent) => {
      event.preventDefault();
      const box = element.getBoundingClientRect();
      const at = { x: event.clientX - box.x - box.width / 2, y: event.clientY - box.y - box.height / 2 };
      setView((was) => zoomedAt(was, Math.exp(-event.deltaY * (event.deltaMode ? 0.05 : 0.0018)), at, picture.size, box));
    };
    element.addEventListener('wheel', wheel, { passive: false });
    return () => element.removeEventListener('wheel', wheel);
  }, [picture.size]);

  const base = room.width ? fitted(picture.size, room) : { width: 0, height: 0 };
  const zoom = (factor: number) => setView((was) => zoomedAt(was, factor, { x: 0, y: 0 }, picture.size, room));
  function move(event: PointerEvent) {
    if (!drag.current) return;
    const [dx, dy] = [event.clientX - drag.current.x, event.clientY - drag.current.y];
    drag.current = { x: event.clientX, y: event.clientY };
    setView((was) => bounded({ ...was, x: was.x + dx, y: was.y + dy }, picture.size, room));
  }
  const end = () => { drag.current = null; };
  return (
    <div
      ref={frame} className={view.zoom > 1 ? 'pictureFrame zoomed' : 'pictureFrame'}
      onPointerDown={(event) => {
        if (event.button !== 0 || (event.target as Element).closest('button')) return;
        event.currentTarget.setPointerCapture(event.pointerId);
        drag.current = { x: event.clientX, y: event.clientY };
      }}
      onPointerMove={move} onPointerUp={end} onPointerCancel={end}
      onDoubleClick={(event) => { if (!(event.target as Element).closest('button')) setView((was) => (was.zoom > 1 ? FIT : zoomedAt(was, 3, { x: 0, y: 0 }, picture.size, room))); }}
    >
      <img
        src={picture.url} alt={t('desk.shot.alt', { name })} draggable={false}
        style={{ width: base.width, height: base.height, transform: `translate(${view.x}px, ${view.y}px) scale(${view.zoom})` }}
      />
      <div className="zoomBar">
        <IconButton icon="minus" label={t('gp.smaller')} disabled={view.zoom <= 1} onClick={() => zoom(1 / STEP)} />
        <button type="button" className="zoomValue" title={t('desk.shot.fit')} onClick={() => setView(FIT)}>
          {Math.round((view.zoom * (base.width || 1) * 100) / picture.size.width)} %
        </button>
        <IconButton icon="plus" label={t('gp.larger')} onClick={() => zoom(STEP)} />
      </div>
    </div>
  );
}

export function PicturePage({ app, device }: { app: AppState; device: Known }) {
  const { go } = useNav();
  const name = shownName(device.name);
  const { asking, shown, failed, shot, again } = usePicture(app, device.id);
  const computer = device.type !== 'phone';
  const loading = shot?.state === 'loading' && shot.bytes > 0;

  async function save() {
    if (!shown) return;
    const saved = await bridge().savePicture(shown.bytes, pictureName(name, shown.at)).catch(() => null);
    if (saved === null) say(t('hub.failed'), true);
    else if (saved) say(t('desk.shot.saved'));
  }
  const copyIt = () => bridge().copyPicture(shown!.bytes).then(() => say(t('desk.copied')), () => say(t('hub.failed'), true));

  let body;
  if (failed) {
    body = (
      <Empty mood="offline" title={t(pictureWhy(failed, computer), { name })}>
        <Button kind="primary" size="large" icon="refresh" onClick={() => void again()}>{t('hub.folders.retry')}</Button>
      </Empty>
    );
  } else if (shown) {
    body = <ZoomPicture picture={shown} name={name} />;
  } else {
    body = (
      <Empty mood="searching" title={loading ? t('desk.shot.loading', { done: size(shot.done), total: size(shot.bytes) }) : t('hub.remote.waiting', { name })}>
        {loading && <progress className="progress wideProgress" value={shot.done} max={shot.bytes} aria-label={t('hub.folders.loading')} />}
      </Empty>
    );
  }
  const about = shown && !failed ? `${time(shown.at.getTime())} · ${shown.size.width} × ${shown.size.height}` : t('desk.viewScreen');
  return (
    <div className="page">
      <PageTitle
        title={name} text={about} onBack={() => go({ view: 'home' })}
        end={shown && !failed && (
          <>
            <IconButton icon="refresh" label={t('desk.refresh')} className={asking ? 'turning' : ''} disabled={asking} onClick={() => void again()} />
            <IconButton icon="copy" label={t('desk.shot.copy')} onClick={() => void copyIt()} />
            <Button kind="primary" icon="save" onClick={() => void save()}>{t('hub.folders.save')}</Button>
          </>
        )}
      />
      {body}
    </div>
  );
}
