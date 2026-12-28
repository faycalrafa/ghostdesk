// The own picture: a chosen file, moved and zoomed in a square, sent as a small JPEG without metadata.

import { useEffect, useRef, useState } from 'react';
import type { KeyboardEvent, PointerEvent } from 'react';

import { say } from '../act.ts';
import { bridge } from '../bridge.ts';
import { t } from '../i18n.ts';
import { Dialog } from '../parts/Dialog.tsx';

const SIDE = 256;
const BYTES_MAX = 49_152;
const QUALITIES = [0.85, 0.7, 0.55];
export const FILE_MAX = 10 * 1024 * 1024;

/** The centre in pixels of the picture, and the zoom from 1 to 4. */
export interface View { x: number; y: number; zoom: number }
export interface Size { w: number; h: number }

/** The square of the picture that is seen: it never leaves the picture. */
export function cut({ w, h }: Size, { x, y, zoom }: View) {
  const side = Math.min(w, h) / Math.min(4, Math.max(1, zoom));
  const within = (value: number, max: number) => Math.min(max - side, Math.max(0, value - side / 2));
  return { x: within(x, w), y: within(y, h), side };
}

/** The view after a move by screen pixels or a change of zoom, with the centre kept inside. */
export function moved(size: Size, view: View, dx: number, dy: number, zoom = view.zoom): View {
  const before = cut(size, view);
  const next = { zoom: Math.min(4, Math.max(1, zoom)), x: before.x + before.side * (0.5 - dx / SIDE), y: before.y + before.side * (0.5 - dy / SIDE) };
  const after = cut(size, next);
  return { zoom: next.zoom, x: after.x + after.side / 2, y: after.y + after.side / 2 };
}

/** A JPEG without its `APP1` to `APP15` and comment segments: a colour profile is one of them. */
export function withoutMetadata(jpeg: Uint8Array): Uint8Array {
  const parts = [jpeg.subarray(0, 2)];
  let at = 2;
  while (at + 3 < jpeg.length && jpeg[at] === 0xff && jpeg[at + 1] !== 0xda) {
    const marker = jpeg[at + 1]!;
    const end = at + 2 + (jpeg[at + 2]! << 8) + jpeg[at + 3]!;
    if (!(marker >= 0xe1 && marker <= 0xef) && marker !== 0xfe) parts.push(jpeg.subarray(at, end));
    at = end;
  }
  parts.push(jpeg.subarray(at));
  const out = new Uint8Array(parts.reduce((sum, part) => sum + part.length, 0));
  parts.reduce((offset, part) => { out.set(part, offset); return offset + part.length; }, 0);
  return out;
}

/** The first quality that fits, in base64; empty when none does. */
function encoded(image: HTMLImageElement, size: Size, view: View): string {
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = SIDE;
  const paper = canvas.getContext('2d')!;
  paper.fillStyle = '#fff'; // ui-exception: paper under what is transparent in a JPEG
  paper.fillRect(0, 0, SIDE, SIDE);
  paper.imageSmoothingQuality = 'high';
  const from = cut(size, view);
  paper.drawImage(image, from.x, from.y, from.side, from.side, 0, 0, SIDE, SIDE);
  for (const quality of QUALITIES) {
    const text = atob(canvas.toDataURL('image/jpeg', quality).split(',')[1] ?? '');
    const bytes = withoutMetadata(Uint8Array.from(text, (c) => c.charCodeAt(0)));
    if (bytes.length <= BYTES_MAX) return btoa(String.fromCharCode(...bytes));
  }
  return '';
}

const STEPS: Record<string, [number, number]> = { ArrowLeft: [-8, 0], ArrowRight: [8, 0], ArrowUp: [0, -8], ArrowDown: [0, 8] };

export function FaceDialog({ file, onClose }: { file: Blob; onClose: () => void }) {
  const [url, setUrl] = useState('');
  const [size, setSize] = useState<Size | null>(null);
  const [view, setView] = useState<View>({ x: 0, y: 0, zoom: 1 });
  const [busy, setBusy] = useState(false);
  const image = useRef<HTMLImageElement>(null);
  const held = useRef<{ x: number; y: number } | null>(null);
  useEffect(() => {
    const made = URL.createObjectURL(file);
    setUrl(made);
    return () => URL.revokeObjectURL(made);
  }, [file]);

  const failed = () => { say(t('desk.faceBad')); onClose(); };
  const move = (dx: number, dy: number) => { if (size) setView((now) => moved(size, now, dx, dy)); };
  const zoom = (to: (now: number) => number) => { if (size) setView((now) => moved(size, now, 0, 0, to(now.zoom))); };
  const keys = (event: KeyboardEvent) => {
    const step = event.target instanceof HTMLInputElement ? undefined : STEPS[event.key];
    const by = event.key === '+' || event.key === '=' ? 0.25 : event.key === '-' ? -0.25 : 0;
    if (!step && !by) return;
    event.preventDefault();
    if (step) move(...step);
    else zoom((now) => now + by);
  };
  const drag = (event: PointerEvent) => {
    const from = held.current;
    if (!from) return;
    held.current = { x: event.clientX, y: event.clientY };
    move(event.clientX - from.x, event.clientY - from.y);
  };

  async function save() {
    const data = size ? encoded(image.current!, size, view) : '';
    if (!data) return failed();
    setBusy(true);
    try {
      await bridge().call('faceSet', data);
      onClose();
    } catch (failure) {
      say((failure as Error).message || t('hub.failed'));
      setBusy(false);
    }
  }

  const from = size && cut(size, view);
  const scale = from ? SIDE / from.side : 0;
  return (
    <Dialog title={t('desk.facePick')} confirm={t(busy ? 'desk.saving' : 'hub.folders.save')} ready={Boolean(size) && !busy} onClose={onClose} onConfirm={save}>
      <div className="faceChoice" onKeyDown={keys}>
        <div
          className="faceSquare" role="application" aria-label={t('desk.faceMove')} tabIndex={0}
          onPointerDown={(event) => { event.currentTarget.setPointerCapture(event.pointerId); held.current = { x: event.clientX, y: event.clientY }; }}
          onPointerMove={drag} onPointerUp={() => { held.current = null; }} onPointerCancel={() => { held.current = null; }}
        >
          {url && (
            <img
              ref={image} src={url} alt="" onError={failed}
              style={from ? { width: size.w * scale, height: size.h * scale, left: -from.x * scale, top: -from.y * scale } : { visibility: 'hidden' }}
              onLoad={(event) => {
                const { naturalWidth: w, naturalHeight: h } = event.currentTarget;
                if (!w || !h) return failed();
                setSize({ w, h });
                setView({ x: w / 2, y: h / 2, zoom: 1 });
              }}
            />
          )}
        </div>
        <input className="slider" type="range" min={1} max={4} step={0.05} value={view.zoom} aria-label={t('desk.faceZoom')} onChange={(event) => { const to = Number(event.target.value); zoom(() => to); }} />
      </div>
    </Dialog>
  );
}
