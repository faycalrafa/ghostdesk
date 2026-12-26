// The channel of the remote page: it opens on entry, ends on leaving, and carries packets in between.

import { useCallback, useEffect, useRef, useState } from 'react';

import type { AppState, RemoteSession } from '../../shared/api.ts';
import { act, quietly } from '../act.ts';
import { bridge } from '../bridge.ts';
import { createRemoteSender } from '../web.ts';

export type Sender = ReturnType<typeof createRemoteSender>;
export type Phase = 'opening' | 'open' | 'ended';

export interface Remote { sender: Sender; session: RemoteSession | undefined; phase: Phase; connect: () => void; releaseAll: () => void }

export function useRemote(app: AppState, device: string): Remote {
  const [sender] = useState<Sender>(() => createRemoteSender({
    post: (_path: string, { id, packets }: { id: string; packets: string[] }) => bridge().call('remoteEvents', id, packets),
    onError: () => {}, // the state says when the channel is gone
  } as unknown as Parameters<typeof createRemoteSender>[0]));
  const version = useRef(0);
  version.current = app.hub?.version ?? 0;
  const [asked, setAsked] = useState(version.current);
  const session = app.hub?.services.remote?.sessions.find((entry) => entry.id === device);
  // A session that had ended before this page asked says nothing about the new one.
  const old = session?.state === 'closed' && version.current <= asked;
  const phase: Phase = !session || old ? 'opening' : session.state === 'closed' ? 'ended' : session.state;

  const connect = useCallback(() => {
    setAsked(version.current);
    void act('remoteOpen', device, 'remote');
  }, [device]);

  useEffect(() => {
    if (phase === 'open') sender.start(device);
    else sender.stop();
  }, [phase, device, sender]);

  useEffect(() => {
    let open = false;
    const start = () => {
      if (open || document.hidden) return;
      open = true;
      connect();
    };
    const end = () => {
      if (!open) return;
      open = false;
      sender.stop();
      quietly('remoteClose', device);
    };
    const look = () => (document.hidden ? end() : start());
    start();
    document.addEventListener('visibilitychange', look);
    window.addEventListener('pagehide', end);
    return () => {
      document.removeEventListener('visibilitychange', look);
      window.removeEventListener('pagehide', end);
      end();
    };
  }, [connect, device, sender]);

  const releaseAll = useCallback(() => sender.releaseAll(), [sender]);
  useEffect(() => {
    window.addEventListener('blur', releaseAll);
    return () => window.removeEventListener('blur', releaseAll);
  }, [releaseAll]);

  return { sender, session, phase, connect, releaseAll };
}
