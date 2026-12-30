// What a message carries: a photo, a file or a voice message.

import { useEffect, useRef, useState } from 'react';
import type { PointerEvent, WheelEvent } from 'react';

import type { Chat, ChatMessage } from '../../shared/api.ts';
import { act } from '../act.ts';
import { bridge } from '../bridge.ts';
import { size } from '../format.ts';
import { t } from '../i18n.ts';
import { IconButton } from '../parts/Button.tsx';
import { Frame } from '../parts/Dialog.tsx';
import { Menu } from '../parts/Menu.tsx';
import { Icon } from '../parts/Icon.tsx';
import { FIT, bounded, fitted, zoomedAt } from '../screen/zoom.ts';
import type { Size, View } from '../screen/zoom.ts';
import { lengthText, shownName } from '../web.ts';
import { within } from './photo.ts';

const SHOWN_SIDE = 280;
const addresses = new Map<string, string>(); // by the hash of the content, for as long as the window lives

export interface Opened { url: string; name: string }

export function Photo({ contact, message, onOpen }: { contact: string; message: ChatMessage; onOpen: (picture: Opened) => void }) {
  const file = message.file!;
  const sha = file.sha!;
  const [url, setUrl] = useState(() => addresses.get(sha) ?? '');
  useEffect(() => {
    if (url || !file.here || message.lost) return;
    void bridge().media(contact, message.id).then((bytes) => {
      const made = addresses.get(sha) ?? URL.createObjectURL(new Blob([bytes.slice()]));
      addresses.set(sha, made);
      setUrl(made);
    }, () => {});
  }, [url, file.here, message.lost, contact, message.id, sha]);
  const { w, h } = within(file.w || SHOWN_SIDE, file.h || SHOWN_SIDE, SHOWN_SIDE);
  const shown = url || (file.thumb ? `data:image/jpeg;base64,${file.thumb}` : '');
  const name = shownName(file.name);
  if (message.lost) return <p className="mediaLost"><Icon name="photo" size={18} /><span>{t('desk.lostMedia')}</span></p>;
  return (
    <button
      type="button" className="photo" style={{ width: w, aspectRatio: `${w} / ${h}` }} aria-label={`${t('desk.photo')} ${name}`} disabled={!url}
      onClick={() => onOpen({ url, name })}
    >
      {shown ? <img src={shown} alt="" draggable={false} /> : <Icon name="photo" size={22} />}
    </button>
  );
}

/** A ring that fills as the file arrives. */
function Ring({ done, total }: { done: number; total: number }) {
  const length = 2 * Math.PI * 16;
  return (
    <svg className="ring" viewBox="0 0 36 36" aria-hidden="true">
      <circle cx="18" cy="18" r="16" />
      <circle className="ringDone" cx="18" cy="18" r="16" strokeDasharray={`${total ? (length * done) / total : 0} ${length}`} />
    </svg>
  );
}

export function FileRow({ contact, message, chat, name }: { contact: string; message: ChatMessage; chat: Chat; name: string }) {
  const file = message.file!;
  const fetch = chat.fetches.find((entry) => entry.message === message.id);
  const sent = message.out ? chat.sends?.find((entry) => entry.message === message.id) : undefined;
  const lost = message.lost || (fetch?.state === 'failed' && fetch.why === 'missing');
  let line = size(file.size);
  if (lost) line = t('desk.lostMedia');
  else if (fetch?.state === 'failed' && fetch.why === 'space') line = t('desk.fetchSpace');
  else if (fetch?.state === 'failed' && fetch.why === 'storage') line = t('desk.fetchStorage');
  else if (fetch?.again && fetch.done === 0) line = t('desk.startedAgain');
  else if (fetch?.state === 'paused') line = fetch.by === 'them' ? t('desk.pausedByThem', { name }) : t('desk.pausedAt', { done: size(fetch.done) });
  else if (fetch?.state === 'waiting') line = fetch.done > 0 ? t('desk.fetchPaused', { done: size(fetch.done), name }) : t('desk.waitingDevice', { name });
  else if (fetch?.state === 'running') line = `${size(fetch.done)} / ${size(fetch.total)}${fetch.speed ? ` · ${size(fetch.speed)}/s` : ''}`;
  else if (sent?.state === 'paused') line = sent.by === 'them' ? t('desk.pausedByThem', { name }) : t('desk.pausedAt', { done: size(sent.done) });
  else if (sent) line = `${size(sent.done)} / ${size(sent.total)}${sent.speed ? ` · ${size(sent.speed)}/s` : ''}`;
  let end = null;
  let more = null;
  if (fetch && fetch.state !== 'failed') {
    end = (
      <span className="fileRing">
        <Ring done={fetch.done} total={fetch.total} />
        {fetch.state === 'paused'
          ? <IconButton icon="play" size={16} label={t('desk.goOn')} onClick={() => void act('chatFetchGo', contact, message.id)} />
          : <IconButton icon="pause" size={16} label={t('desk.pause')} onClick={() => void act('chatFetchPause', contact, message.id)} />}
      </span>
    );
    more = <Menu label={t('hub.chat.more')} items={[{ label: t('desk.cancelDownload'), icon: 'close', danger: true, onClick: () => void act('chatFetchStop', contact, message.id) }]} />;
  } else if (sent && !lost) {
    end = (
      <span className="fileRing">
        <Ring done={sent.done} total={sent.total} />
        {sent.by === 'me'
          ? <IconButton icon="play" size={16} label={t('desk.goOn')} onClick={() => void act('chatSendGo', contact, message.id)} />
          : <IconButton icon="pause" size={16} label={t('desk.pause')} onClick={() => void act('chatSendPause', contact, message.id)} />}
      </span>
    );
  } else if (fetch && !lost) {
    end = <IconButton icon="refresh" label={t('hub.folders.retry')} onClick={() => void act('chatFetch', contact, message.id)} />;
  } else if (file.saved && !message.out) {
    end = <IconButton icon="check" label={t('desk.showFile')} onClick={() => void act('revealDownloads')} />;
  } else if (!lost && !message.out && (file.here || file.holder)) {
    end = <IconButton icon="save" label={t('hub.folders.download')} onClick={() => void act(file.holder ? 'chatFetch' : 'chatSave', contact, message.id)} />;
  }
  return (
    <div className="fileRow">
      <span className="tile">
        {file.thumb && !lost ? <img className="fileThumb" src={`data:image/jpeg;base64,${file.thumb}`} alt="" draggable={false} /> : <Icon name="file" size={20} />}
      </span>
      <span className="rowWords">
        <span className="rowTitle" dir="auto">{shownName(file.name)}</span>
        <span className="rowText">{line}</span>
      </span>
      {end}
      {more}
    </div>
  );
}

export function VoiceRow({ contact, message, chat }: { contact: string; message: ChatMessage; chat: Chat }) {
  const file = message.file!;
  const playing = chat.playing?.message === message.id ? chat.playing : null;
  const total = file.ms ?? 0;
  if (message.lost) return <p className="mediaLost"><Icon name="mic" size={18} /><span>{t('desk.lostMedia')}</span></p>;
  return (
    <div className="voiceRow">
      <IconButton
        icon={playing ? 'pause' : 'play'} label={`${t(playing ? 'hub.cast.pause' : 'hub.cast.play')} · ${t('desk.voiceMessage')}`}
        disabled={!file.here || !chat.voice} onClick={() => void act('chatPlay', contact, message.id, !playing)}
      />
      <progress className="progress" aria-label={t('desk.voiceMessage')} value={playing?.ms ?? 0} max={total || 1} />
      <span className="voiceTime">{lengthText(playing?.ms ?? total)}</span>
    </div>
  );
}

/** The photo as large as the window allows. The wheel and a double click bring it nearer, a drag moves it. */
export function PhotoView({ picture, onClose }: { picture: Opened; onClose: () => void }) {
  const frame = useRef<HTMLDivElement>(null);
  const [real, setReal] = useState<Size>({ width: 0, height: 0 });
  const [view, setView] = useState<View>(FIT);
  const held = useRef<{ x: number; y: number } | null>(null);
  const box = (): Size => ({ width: frame.current?.clientWidth ?? 0, height: frame.current?.clientHeight ?? 0 });
  const from = (event: { clientX: number; clientY: number }) => {
    const edge = frame.current!.getBoundingClientRect();
    return { x: event.clientX - edge.x - edge.width / 2, y: event.clientY - edge.y - edge.height / 2 };
  };
  const zoom = (factor: number, at: { x: number; y: number }) => setView((now) => zoomedAt(now, factor, at, real, box()));
  const base = real.width ? fitted(real, box()) : null;
  function drag(event: PointerEvent) {
    const was = held.current;
    if (!was) return;
    held.current = { x: event.clientX, y: event.clientY };
    setView((now) => bounded({ ...now, x: now.x + event.clientX - was.x, y: now.y + event.clientY - was.y }, real, box()));
  }
  return (
    <Frame title={picture.name} onClose={onClose} className="photoView" close>
      <div
        ref={frame} className={view.zoom > 1 ? 'pictureFrame zoomed' : 'pictureFrame'}
        onWheel={(event: WheelEvent) => zoom(Math.exp(-event.deltaY / 400), from(event))}
        onDoubleClick={(event) => (view.zoom > 1 ? setView(FIT) : zoom(2.5, from(event)))}
        onPointerDown={(event) => { held.current = { x: event.clientX, y: event.clientY }; event.currentTarget.setPointerCapture(event.pointerId); }}
        onPointerMove={drag} onPointerUp={() => { held.current = null; }} onPointerCancel={() => { held.current = null; }}
      >
        <img
          src={picture.url} alt={picture.name} draggable={false}
          onLoad={({ currentTarget }) => setReal({ width: currentTarget.naturalWidth, height: currentTarget.naturalHeight })}
          style={base ? { width: base.width, height: base.height, transform: `translate(${view.x}px, ${view.y}px) scale(${view.zoom})` } : { maxWidth: '100%', maxHeight: '100%' }}
        />
      </div>
    </Frame>
  );
}
