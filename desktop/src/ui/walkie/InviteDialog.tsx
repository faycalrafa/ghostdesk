import { useEffect, useState } from 'react';

import type { Member } from '../../shared/api.ts';
import { bridge } from '../bridge.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Sheet } from '../parts/Dialog.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Row } from '../parts/Row.tsx';
import { inviteRows } from './inviteRows.ts';
import type { InviteState } from './inviteRows.ts';

const ASKED_MS = 60_000;
const WORDS: Record<InviteState, string> = { can: 'hub.online', asked: 'desk.invited', inside: 'desk.inChannel', offline: 'hub.offline' };

export function InviteDialog({ channel, members, devices, onClose }: { channel: string; members: Member[]; devices: Known[]; onClose: () => void }) {
  const [asked, setAsked] = useState<Record<string, number>>({});
  const [problems, setProblems] = useState<Record<string, string>>({});
  useEffect(() => { // an invitation nobody took can be sent again
    const next = Math.min(...Object.values(asked));
    if (!Number.isFinite(next)) return undefined;
    const timer = setTimeout(() => setAsked((was) => Object.fromEntries(Object.entries(was).filter(([, at]) => at > Date.now()))), Math.max(0, next - Date.now()) + 20);
    return () => clearTimeout(timer);
  }, [asked]);
  async function invite(id: string) {
    setProblems((was) => ({ ...was, [id]: '' }));
    setAsked((was) => ({ ...was, [id]: Date.now() + ASKED_MS }));
    try {
      await bridge().call('walkieInvite', id);
    } catch (error) {
      setAsked(({ [id]: _, ...rest }) => rest);
      setProblems((was) => ({ ...was, [id]: (error as Error).message || t('hub.failed') }));
    }
  }
  const rows = inviteRows(devices, members, Object.keys(asked));
  return (
    <Sheet title={t('desk.inviteTo', { channel })} onClose={onClose}>
      {rows.length === 0 ? <Empty mood="calm" title={t('hub.folders.noDevices')} /> : (
        <div className="card">
          {rows.map(({ device, name, state }) => (
            <Row
              key={device.id} icon={deviceIcon(device)} presence={state === 'offline' ? 'off' : 'on'} title={name} dim={state === 'offline'}
              text={problems[device.id] ? <span className="warn">{problems[device.id]}</span> : t(WORDS[state])}
              end={state === 'can' && <Button kind="primary" onClick={() => void invite(device.id)}>{t('hub.walkie.invite')}</Button>}
            />
          ))}
        </div>
      )}
    </Sheet>
  );
}
