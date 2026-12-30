// Where the window is. One place for each part, so that coming back to a part finds it as it was left.

import { createContext, useContext, useSyncExternalStore } from 'react';

export const TABS = ['chats', 'devices', 'folders', 'settings'] as const;
export type Tab = (typeof TABS)[number];
export type DeviceView = 'home' | 'connection' | 'remote' | 'screen' | 'av' | 'cast' | 'transfers';

export interface Place {
  tab: Tab;
  device: string;
  /** The key of a friend whose page is shown in place of a device. */
  person: string;
  view: DeviceView;
  chat: string;
  /** The Chats part shows the walkie-talkie channels. */
  channels: boolean;
  /** The call is shown in place of the page. */
  call: boolean;
  /** The live screen is shown in place of the page. */
  live: boolean;
  folder: string;
  setting: string;
  /** On a narrow window: the content is shown and not the list. */
  opened: boolean;
}

export const SETTING_PARENTS: Record<string, string> = { servers: 'internet' };

export const START: Place = { tab: 'chats', device: '', person: '', view: 'home', chat: '', channels: false, call: false, live: false, folder: '', setting: '', opened: false };

/** The place after a move. Another part starts with its list, unless something in it was named. */
export function moved(place: Place, to: Partial<Place>): Place {
  // The walkie-talkie was a part of its own: that place is now a page of the chats.
  if ((to.tab as string | undefined) === 'walkie') to = { ...to, tab: 'chats', channels: true };
  const next = { ...place, ...to };
  // A move to anything else leaves the page of the call or live screen.
  if (to.call === undefined && Object.keys(to).some((key) => key !== 'opened')) next.call = false;
  if (to.live === undefined && Object.keys(to).some((key) => key !== 'opened')) next.live = false;
  if (to.chat && to.channels === undefined) next.channels = false;
  if (to.device !== undefined && to.view === undefined) next.view = 'home';
  if (to.device !== undefined && to.person === undefined) next.person = '';
  if (to.person) Object.assign(next, { device: '', view: 'home' });
  if (to.opened === undefined) {
    if (to.call || to.live || to.device || to.person || to.chat || to.folder || to.setting || (to.view && to.view !== 'home')) next.opened = true;
    else if (to.tab) next.opened = false;
  }
  return next;
}

export interface Nav { place: Place; wide: boolean; go: (to: Partial<Place>) => void }

export const NavContext = createContext<Nav>({ place: START, wide: true, go: () => {} });
export const useNav = () => useContext(NavContext);

const WIDE = '(min-width: 720px)';

export function useWide(): boolean {
  return useSyncExternalStore((tell) => {
    const query = window.matchMedia(WIDE);
    query.addEventListener('change', tell);
    return () => query.removeEventListener('change', tell);
  }, () => window.matchMedia(WIDE).matches, () => true);
}
