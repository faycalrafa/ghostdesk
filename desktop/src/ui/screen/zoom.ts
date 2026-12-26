// Zoom and place of a picture in its frame, as pure functions. `x` and `y` are the picture's middle, from the frame's.

export interface View { zoom: number; x: number; y: number }
export interface Size { width: number; height: number }

export const FIT: View = { zoom: 1, x: 0, y: 0 };
export const ZOOM_MAX = 8;

/** The size at zoom 1: the whole picture in the frame, never larger than it is. */
export function fitted(picture: Size, frame: Size): Size {
  const scale = Math.min(1, frame.width / picture.width, frame.height / picture.height);
  return { width: picture.width * scale, height: picture.height * scale };
}

/** The picture cannot leave the frame: at least its edge stays at the frame's edge. */
export function bounded(view: View, picture: Size, frame: Size): View {
  const base = fitted(picture, frame);
  const zoom = Math.min(ZOOM_MAX, Math.max(1, view.zoom));
  const room = (size: number, frameSize: number) => Math.max(0, (size * zoom - frameSize) / 2);
  const keep = (value: number, most: number) => Math.min(most, Math.max(-most, value)) || 0;
  return { zoom, x: keep(view.x, room(base.width, frame.width)), y: keep(view.y, room(base.height, frame.height)) };
}

/** Zooms so that what lies under the pointer stays there. `at` is measured from the frame's middle. */
export function zoomedAt(view: View, factor: number, at: { x: number; y: number }, picture: Size, frame: Size): View {
  const zoom = Math.min(ZOOM_MAX, Math.max(1, view.zoom * factor));
  const real = zoom / view.zoom;
  return bounded({ zoom, x: at.x - (at.x - view.x) * real, y: at.y - (at.y - view.y) * real }, picture, frame);
}

const SAID = ['permission', 'unavailable', 'slow', 'declined', 'timeout', 'full', 'unpaired', 'invalid'];

/** The word key for why there is no picture. A phone and a computer need different help. */
export function pictureWhy(why: string, computer: boolean): string {
  if (why === 'permission') return computer ? 'desk.shot.permissionComputer' : 'desk.shot.permissionPhone';
  return SAID.includes(why) ? `desk.shot.${why}` : 'desk.shot.other';
}

/** "GhostDesk Pixel 8 2026-12-26 09.41.07.png" */
export function pictureName(device: string, at: Date): string {
  const two = (value: number) => String(value).padStart(2, '0');
  const day = `${at.getFullYear()}-${two(at.getMonth() + 1)}-${two(at.getDate())}`;
  return `GhostDesk ${device.replace(/[/\\:*?"<>|]/g, ' ').trim()} ${day} ${two(at.getHours())}.${two(at.getMinutes())}.${two(at.getSeconds())}.png`;
}
