// The other side's screen in a call, and, once it allowed control, this computer's pointer and keys on it.

import { useEffect, useRef } from 'react';
import type { KeyboardEvent, PointerEvent, WheelEvent } from 'react';

import type { AppState } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { useRemote } from '../remote/useRemote.ts';
import { action, button, key, pointPacket, scroll, text } from '../web.ts';

interface Size { width: number; height: number }

/** Where (x, y) of the box is on the contained picture, as parts of 65535; null on the letter boxes. */
export function pictureAt(box: Size, picture: Size, x: number, y: number): { x: number; y: number } | null {
  if (!box.width || !box.height || !picture.width || !picture.height) return null;
  const scale = Math.min(box.width / picture.width, box.height / picture.height);
  const [w, h] = [picture.width * scale, picture.height * scale];
  const px = (x - (box.width - w) / 2) / w;
  const py = (y - (box.height - h) / 2) / h;
  if (px < 0 || px > 1 || py < 0 || py > 1) return null;
  return { x: Math.round(px * 65535), y: Math.round(py * 65535) };
}

const REPEAT_MS = 250;
const BUTTON_OF = [0, 1, 2]; // the browser's left, middle, right are the packet's
const PHONE_KEYS = [[6, 'hub.remote.back'], [7, 'hub.remote.home'], [18, 'desk.callRecent']] as const;
const modsOf = (e: KeyboardEvent) => (e.shiftKey ? 1 : 0) | (e.ctrlKey ? 2 : 0) | (e.altKey ? 4 : 0) | (e.metaKey ? 8 : 0);

interface ControlProps { app: AppState; device: string; phone: boolean; video: () => HTMLVideoElement | null }

function Control({ app, device, phone, video }: ControlProps) {
  const { sender, releaseAll } = useRemote(app, device);
  const down = useRef<{ x: number; y: number; timer: ReturnType<typeof setInterval> } | null>(null);
  const moveFrame = useRef<number | null>(null);
  const pendingSpot = useRef<{ x: number; y: number } | null>(null);
  const cancelMove = () => {
    if (moveFrame.current !== null) cancelAnimationFrame(moveFrame.current);
    moveFrame.current = null;
    pendingSpot.current = null;
  };
  const at = (e: { clientX: number; clientY: number; currentTarget: Element }) => {
    const element = video();
    if (!element) return null;
    const box = e.currentTarget.getBoundingClientRect();
    return pictureAt(box, { width: element.videoWidth, height: element.videoHeight }, e.clientX - box.x, e.clientY - box.y);
  };
  const lift = () => {
    cancelMove();
    const held = down.current;
    if (!held) return;
    clearInterval(held.timer);
    down.current = null;
    sender.push(pointPacket(2, held.x, held.y));
  };
  useEffect(() => () => { cancelMove(); if (down.current) clearInterval(down.current.timer); }, []);

  function press(e: PointerEvent) {
    const spot = at(e);
    if (!spot) return;
    (e.currentTarget as HTMLElement).focus();
    e.currentTarget.setPointerCapture(e.pointerId);
    e.preventDefault();
    if (e.button !== 0) {
      const i = BUTTON_OF[e.button];
      if (i === undefined) return;
      sender.push(pointPacket(0, spot.x, spot.y));
      sender.hold(`button ${i}`, button(i, true), button(i, false));
      return;
    }
    lift();
    // Held still, the finger or button is lifted by the other side after a second: it is repeated where it is.
    const timer = setInterval(() => { if (down.current) sender.push(pointPacket(1, down.current.x, down.current.y)); }, REPEAT_MS);
    down.current = { ...spot, timer };
    sender.push(pointPacket(1, spot.x, spot.y));
  }
  function move(e: PointerEvent) {
    const spot = at(e);
    if (!spot) return;
    if (down.current) Object.assign(down.current, spot);
    pendingSpot.current = spot;
    if (moveFrame.current !== null) return;
    moveFrame.current = requestAnimationFrame(() => {
      moveFrame.current = null;
      const latest = pendingSpot.current;
      pendingSpot.current = null;
      if (latest) sender.push(pointPacket(0, latest.x, latest.y));
    });
  }
  function release(e: PointerEvent) {
    if (e.button === 0 || e.type === 'pointercancel') lift();
    else if (BUTTON_OF[e.button] !== undefined) sender.release(`button ${BUTTON_OF[e.button]}`);
  }
  function type(e: KeyboardEvent, pressed: boolean) {
    e.preventDefault();
    e.stopPropagation();
    if (pressed && e.ctrlKey && e.altKey && e.key.toLowerCase() === 'q') return (e.currentTarget as HTMLElement).blur();
    if (e.key.length === 1 && !e.ctrlKey && !e.altKey && !e.metaKey) {
      if (pressed) for (const packet of text(e.key)) sender.push(packet);
    } else if (pressed) {
      sender.hold(`key ${e.code}`, key(true, modsOf(e), e.code), key(false, modsOf(e), e.code));
    } else {
      sender.release(`key ${e.code}`);
    }
  }
  const tap = (code: number) => {
    sender.push(action(code, true));
    sender.push(action(code, false));
  };
  return (
    <>
      <div
        className="sharedSurface" role="application" tabIndex={0} aria-label={t('desk.callControlSurface')}
        onPointerDown={press} onPointerMove={move} onPointerUp={release} onPointerCancel={release}
        onWheel={(e: WheelEvent) => sender.push(scroll(e.deltaX * 1.2, e.deltaY * 1.2))}
        onContextMenu={(e) => e.preventDefault()}
        onKeyDown={(e) => type(e, true)} onKeyUp={(e) => type(e, false)}
        onBlur={() => { lift(); releaseAll(); }}
      />
      {phone && (
        <div className="phoneKeys">
          {PHONE_KEYS.map(([code, label]) => <Button key={code} onClick={() => tap(code)}>{t(label)}</Button>)}
        </div>
      )}
    </>
  );
}

export interface SharedProps { app: AppState; device: string; name: string; track: MediaStreamTrack; control: boolean; phone: boolean }

export function SharedScreen({ app, device, name, track, control, phone }: SharedProps) {
  const video = useRef<HTMLVideoElement>(null);
  useEffect(() => {
    const element = video.current!;
    element.srcObject = new MediaStream([track]);
    return () => { element.srcObject = null; };
  }, [track]);
  return (
    <div className={control ? 'sharedScreen controlled' : 'sharedScreen'}>
      <div className="sharedPicture">
        <video ref={video} className="callPicture" aria-label={name} autoPlay muted playsInline />
        {control && <Control app={app} device={device} phone={phone} video={() => video.current} />}
      </div>
    </div>
  );
}
