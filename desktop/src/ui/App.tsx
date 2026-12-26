import { useEffect, useMemo, useReducer } from 'react';

import { useAppState } from './bridge.ts';
import { knownDevices } from './devices/deviceModel.ts';
import { useLanguage } from './i18n.ts';
import { NavContext, START, TABS, moved, useWide } from './nav.ts';
import type { Place } from './nav.ts';
import { Toast } from './parts/Toast.tsx';
import { Requests } from './requests/Requests.tsx';
import { Offline } from './shell/Offline.tsx';
import { Rail } from './shell/Rail.tsx';
import { Shell } from './shell/Shell.tsx';
import { unreadTotal } from './web.ts';

/** Ctrl+1 to Ctrl+5, and nothing for a file that was dropped beside its place. */
function useWindowKeys(go: (to: Partial<Place>) => void) {
  useEffect(() => {
    const press = (event: KeyboardEvent) => {
      const tab = event.ctrlKey && !event.altKey && !event.shiftKey && !event.metaKey ? TABS[Number(event.key) - 1] : undefined;
      if (!tab || document.querySelector('dialog[open], .capturing')) return;
      event.preventDefault();
      go({ tab });
    };
    const still = (event: Event) => event.preventDefault();
    window.addEventListener('keydown', press);
    window.addEventListener('dragover', still);
    window.addEventListener('drop', still);
    return () => {
      window.removeEventListener('keydown', press);
      window.removeEventListener('dragover', still);
      window.removeEventListener('drop', still);
    };
  }, [go]);
}

export function App() {
  useLanguage();
  const app = useAppState();
  const wide = useWide();
  const [place, go] = useReducer(moved, START);
  const nav = useMemo(() => ({ place, wide, go }), [place, wide]);
  const { hub, nearby, status } = app;
  const devices = useMemo(() => knownDevices(hub, nearby), [hub, nearby]);
  const unread = unreadTotal(hub?.services.chat?.threads);
  useEffect(() => { document.title = unread ? `(${unread}) GhostDesk` : 'GhostDesk'; }, [unread]);
  useWindowKeys(go);

  if (app.connection !== 'up' || !hub) return <><Offline connection={app.connection} /><Toast /></>;
  return (
    <NavContext value={nav}>
      <Shell app={app} devices={devices} rail={<Rail unread={unread} onAir={Boolean(hub.services.walkie?.channel)} update={Boolean(status?.update.available)} />} />
      <Requests app={app} />
      <Toast />
    </NavContext>
  );
}
