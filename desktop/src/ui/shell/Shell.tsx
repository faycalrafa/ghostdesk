import { useEffect, useState } from 'react';
import type { ReactNode } from 'react';

import type { AppState } from '../../shared/api.ts';
import { quietly } from '../act.ts';
import { AskScreen } from '../call/AskScreen.tsx';
import { CallBar } from '../call/CallBar.tsx';
import { CallPage } from '../call/CallPage.tsx';
import { Ringing } from '../call/Ringing.tsx';
import { faceOf } from '../parts/Face.ts';
import { useCall } from '../call/useCall.ts';
import { AskLive } from '../live/AskLive.tsx';
import { LiveBar } from '../live/LiveBar.tsx';
import { LivePage } from '../live/LivePage.tsx';
import { useLive } from '../live/useLive.ts';
import { SoundPage } from '../av/SoundPage.tsx';
import { CastBar } from '../cast/CastBar.tsx';
import { CastPage } from '../cast/CastPage.tsx';
import { ChatList, chatEntries } from '../chat/ChatList.tsx';
import { ThreadPage } from '../chat/Thread.tsx';
import { AddPerson } from '../devices/AddPerson.tsx';
import { DeviceList } from '../devices/DeviceList.tsx';
import { DevicePage, PeerPage } from '../devices/DevicePage.tsx';
import { ConnectionPage } from '../devices/Connection.tsx';
import { TransfersPage } from '../transfers/Transfers.tsx';
import { PersonPage } from '../devices/PersonPage.tsx';
import type { Known } from '../devices/deviceModel.ts';
import { Browse } from '../folders/Browse.tsx';
import { FolderList, MINE } from '../folders/FolderList.tsx';
import { Shares } from '../folders/Shares.tsx';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Dialog } from '../parts/Dialog.tsx';
import { Empty } from '../parts/Empty.tsx';
import { RemotePage } from '../remote/RemotePage.tsx';
import { PicturePage } from '../screen/Picture.tsx';
import { ServerAskDialog, isServerLink } from '../settings/Servers.tsx';
import { SettingsList, SettingsPage, pageOf } from '../settings/Settings.tsx';
import { WalkieList } from '../walkie/Lobby.tsx';
import { WalkiePage } from '../walkie/Walkie.tsx';
import { Layout } from './Layout.tsx';
import { LinkBar } from './LinkBar.tsx';
import { VersionBar } from './VersionBar.tsx';

interface ShellProps { app: AppState; devices: Known[]; rail: ReactNode }
interface Part { list: ReactNode; page: ReactNode }

const nothing = (text: string) => <div className="whole"><Empty mood="calm" title={text} /></div>;

// A wide window never shows an empty half: the first entry stands there until one is chosen.

function DevicesPart({ app, devices }: Omit<ShellProps, 'rail'>): Part {
  const { place, wide } = useNav();
  if (place.view === 'transfers') return { list: <DeviceList app={app} devices={devices} chosen="" />, page: <TransfersPage app={app} /> };
  if (place.device.startsWith('ts:')) {
    const peerId = place.device.slice(3);
    const peer = app.peers.find((entry) => entry.id === peerId);
    const list = <DeviceList app={app} devices={devices} chosen={peer ? place.device : ''} />;
    return { list, page: peer ? <PeerPage key={place.device} peer={peer} /> : nothing(t('hub.gone')) };
  }
  if (place.person) {
    // A card can give a friend another key: the device that was the key leads to them.
    const person = app.hub?.friends?.find((entry) => entry.key === place.person || entry.devices.includes(place.person));
    const list = <DeviceList app={app} devices={devices} chosen={person?.key ?? ''} />;
    return { list, page: person ? <PersonPage key={person.key} app={app} person={person} devices={devices} /> : nothing(t('hub.gone')) };
  }
  const first = devices.find((entry) => entry.relation === 'own') ?? devices[0];
  const device = devices.find((entry) => entry.id === place.device) ?? (wide && !place.device ? first : undefined);
  const chosen = device?.relation === 'friend' && device.person ? device.person : device?.id ?? '';
  const list = <DeviceList app={app} devices={devices} chosen={chosen} />;
  if (!device) return { list, page: nothing(t(place.device ? 'hub.gone' : 'hub.choose')) };
  const props = { app, device, key: device.id };
  const { key, ...rest } = props;
  const pages = {
    home: <DevicePage key={key} {...rest} />, connection: <ConnectionPage key={key} {...rest} />,
    remote: <RemotePage key={key} {...rest} />, screen: <PicturePage key={key} {...rest} />,
    av: <SoundPage key={key} {...rest} />, cast: <CastPage key={key} {...rest} devices={devices} />,
  };
  return { list, page: pages[place.view] };
}

function ChatsPart({ app, devices }: Omit<ShellProps, 'rail'>): Part {
  const { place, wide } = useNav();
  if (place.channels) return ChannelsPart({ app, devices });
  const { open, others } = chatEntries(app.hub?.services.chat?.threads, devices);
  const all = [...open, ...others];
  // The first message turns a device's chat into its person's: what was opened by the device stays open.
  // A cleared history leaves only the person's devices: the chat stays open on one of them.
  const chosen = all.find((item) => item.id === place.chat) ?? open.find((item) => item.thread?.ids?.includes(place.chat ?? ''))
    ?? (place.chat ? others.find((item) => item.device?.person === place.chat) : undefined);
  const entry = chosen ?? (wide && !place.chat ? open[0] : undefined);
  return {
    list: <ChatList app={app} devices={devices} chosen={entry?.id ?? ''} />,
    page: entry ? <ThreadPage key={entry.id} app={app} entry={entry} /> : nothing(t(place.chat ? 'hub.gone' : 'desk.chooseChat')),
  };
}

function FoldersPart({ app, devices }: Omit<ShellProps, 'rail'>): Part {
  const { place } = useNav();
  const chosen = place.folder || MINE;
  const device = devices.find((entry) => entry.id === chosen);
  let page = nothing(t('hub.gone'));
  if (chosen === MINE) page = <Shares app={app} devices={devices} />;
  else if (device) page = <Browse key={device.id} app={app} device={device} />;
  return { list: <FolderList app={app} devices={devices} chosen={chosen} />, page };
}

function ChannelsPart({ app, devices }: Omit<ShellProps, 'rail'>): Part {
  const walkie = app.hub?.services.walkie;
  if (!walkie) return { list: null, page: nothing(t('hub.failed')) };
  return { list: <WalkieList walkie={walkie} />, page: <WalkiePage walkie={walkie} devices={devices} /> };
}

function SettingsPart({ app }: Omit<ShellProps, 'rail'>): Part {
  const { place } = useNav();
  const page = pageOf(place.setting);
  return { list: <SettingsList app={app} chosen={page.id} />, page: <SettingsPage key={page.id} app={app} page={page} /> };
}

/** The part of the window that was chosen: its list and its page. */
export function Shell({ app, devices, rail }: ShellProps) {
  const { place } = useNav();
  const parts = {
    devices: DevicesPart({ app, devices }), chats: ChatsPart({ app, devices }), folders: FoldersPart({ app, devices }),
    settings: SettingsPart({ app, devices }),
  };
  const { list, page } = parts[place.tab];
  // A call and a live screen run independently; each gets a bar on top when its page is left.
  const view = useCall(app);
  const liveView = useLive(app);
  const call = view.call && view.call.state !== 'ringing_in' ? view.call : null;
  const live = liveView.live && liveView.live.state !== 'ringing_in' ? liveView.live : null;
  const callShown = Boolean(call && place.call);
  const liveShown = Boolean(live && place.live && !callShown);
  // A code that the app was started with: shown whatever part of the window is open.
  const [link, setLink] = useState('');
  useEffect(() => {
    if (!app.system?.link) return;
    setLink(app.system.link);
    quietly('linkTaken');
  }, [app.system?.link]);
  return (
    <>
      <Layout rail={rail} list={list} bar={<CastBar app={app} />}>
        <VersionBar app={app} />
        <LinkBar hub={app.hub} />
        {call && !callShown && <CallBar call={call} />}
        {live && !liveShown && <LiveBar live={live} onStop={liveView.end} />}
        {callShown ? <CallPage app={app} view={view} /> : liveShown ? <LivePage app={app} view={liveView} /> : page}
      </Layout>
      {view.call?.state === 'ringing_in' && <Ringing key={view.call.id} name={view.name} person={view.call.contact} face={faceOf(app.hub, view.call.contact)} />}
      {view.call?.ask && <AskScreen name={view.name} what={view.call.ask} onAnswer={view.answer} />}
      {liveView.asking && (
        <AskLive
          name={liveView.name} want={liveView.live?.want ?? 'view'} sources={liveView.sources}
          onAccept={(kind) => void liveView.accept(kind)} onPick={(id) => void liveView.pick(id)} onCancel={liveView.decline}
        />
      )}
      {link && (isServerLink(link)
        ? <ServerAskDialog key={link} link={link} onClose={() => setLink('')} />
        : <AddPerson key={link} app={app} initial={link} onClose={() => setLink('')} />)}
      {view.closing && (
        <Dialog title={t('desk.callEndWith', { name: view.name })} confirm={t('desk.callEnd')} danger onClose={view.keep} onConfirm={view.endAndClose} />
      )}
      {!view.closing && liveView.closing && (
        <Dialog title={t('desk.liveTitle', { name: liveView.name })} confirm={t('desk.callStop')} danger onClose={liveView.keep} onConfirm={liveView.endAndClose} />
      )}
    </>
  );
}
