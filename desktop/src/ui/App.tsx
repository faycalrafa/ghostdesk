import { useEffect, useMemo, useReducer } from 'react';

import type { AppState } from '../shared/api.ts';
import { useAppState } from './bridge.ts';
import { DeviceList } from './devices/DeviceList.tsx';
import { DevicePage } from './devices/DevicePage.tsx';
import { knownDevices } from './devices/deviceModel.ts';
import type { Known } from './devices/deviceModel.ts';
import { t, useLanguage } from './i18n.ts';
import { NavContext, START, TABS, moved, useWide } from './nav.ts';
import type { DeviceView, Place } from './nav.ts';
import { Empty } from './parts/Empty.tsx';
import { Toast } from './parts/Toast.tsx';
import { RemotePage } from './remote/RemotePage.tsx';
import { Requests } from './requests/Requests.tsx';
import { PicturePage } from './screen/Picture.tsx';
import { Layout } from './shell/Layout.tsx';
import { LinkBar } from './shell/LinkBar.tsx';
import { Offline } from './shell/Offline.tsx';
import { Rail } from './shell/Rail.tsx';
import { unreadTotal } from './web.ts';

function DeviceContent({ app, device, view }: { app: AppState; device: Known; view: DeviceView }) {
  if (view === 'remote') return <RemotePage app={app} device={device} />;
  if (view === 'screen') return <PicturePage app={app} device={device} />;
  return <DevicePage app={app} device={device} />;
}

export function App() {
  useLanguage();
  const app = useAppState();
  const wide = useWide();
  const [place, go] = useReducer(moved, START);
  const nav = useMemo(() => ({ place, wide, go: (to: Partial<Place>) => go(to) }), [place, wide]);
  const { hub, nearby, status } = app;
  const devices = useMemo(() => knownDevices(hub, nearby), [hub, nearby]);
  const unread = unreadTotal(hub?.services.chat?.threads);

  useEffect(() => { document.title = unread ? `(${unread}) GhostDesk` : 'GhostDesk'; }, [unread]);
  useEffect(() => {
    const press = (event: KeyboardEvent) => {
      const tab = event.ctrlKey && !event.altKey && !event.shiftKey && !event.metaKey ? TABS[Number(event.key) - 1] : undefined;
      if (!tab || document.querySelector('dialog[open], .capturing')) return;
      event.preventDefault();
      go({ tab });
    };
    const still = (event: Event) => event.preventDefault(); // a file dropped beside its place opens nothing
    window.addEventListener('keydown', press);
    window.addEventListener('dragover', still);
    window.addEventListener('drop', still);
    return () => {
      window.removeEventListener('keydown', press);
      window.removeEventListener('dragover', still);
      window.removeEventListener('drop', still);
    };
  }, []);

  if (app.connection !== 'up' || !hub) return <><Offline connection={app.connection} /><Toast /></>;

  // A wide window never shows an empty half: the first device stands there until one is chosen.
  const device = devices.find((entry) => entry.id === place.device) ?? (wide && !place.device ? devices[0] : undefined);
  return (
    <NavContext value={nav}>
      <Layout
        rail={<Rail unread={unread} onAir={Boolean(hub.services.walkie?.channel)} update={Boolean(status?.update.available)} />}
        list={<DeviceList app={app} devices={devices} chosen={device?.id ?? ''} />}
      >
        <LinkBar hub={hub} />
        {device ? <DeviceContent key={device.id} app={app} device={device} view={place.view} />
          : <div className="whole"><Empty mood="calm" title={t(place.device ? 'hub.gone' : 'hub.choose')} /></div>}
      </Layout>
      <Requests app={app} />
      <Toast />
    </NavContext>
  );
}
