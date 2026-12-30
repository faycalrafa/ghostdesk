// Reached over the Internet: the switch, how it stands, what to give to people, and the relays.

import { useState } from 'react';

import type { AppState, NetState } from '../../shared/api.ts';
import { act, copy } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { SwitchRow } from '../parts/Switch.tsx';
import { shownName } from '../web.ts';
import { Directory } from './Directory.tsx';

const STATES: Record<NetState['state'], string> = {
  off: 'desk.netNone', starting: 'desk.netConnecting', ready: 'desk.netReady', offline: 'desk.netNone',
};

export const relayLines = (text: string) => text.split('\n').map((line) => line.trim()).filter(Boolean);

function Relays({ list }: { list: string[] }) {
  const [open, setOpen] = useState(false);
  const [typed, setTyped] = useState<string | null>(null);
  const text = typed ?? list.join('\n');
  const save = async (relays: string[]) => { if (await act('netSet', { relays })) setTyped(null); };
  if (!open) return <Card><div className="row"><Button onClick={() => setOpen(true)}>{t('desk.netMore')}</Button></div></Card>;
  return (
    <Card title={t('desk.netMore')}>
      <div className="row">
        <label className="field rowWords">
          <span className="fieldLabel">{t('desk.netRelays')}</span>
          <textarea className="input relayInput" rows={6} spellCheck={false} value={text} onChange={(event) => setTyped(event.target.value)} />
        </label>
      </div>
      <div className="row">
        <Button kind="primary" disabled={typed === null} onClick={() => void save(relayLines(text))}>{t('hub.folders.save')}</Button>
        <Button onClick={() => void save([])}>{t('desk.netUsual')}</Button>
      </div>
    </Card>
  );
}

export function Internet({ app: { hub, nearby } }: { app: AppState }) {
  const { go } = useNav();
  const net = hub?.services.net;
  const user = nearby?.account?.user;
  return (
    <>
      <Card>
        <SwitchRow label={t('desk.netSwitch')} text={t('desk.netText')} on={Boolean(net?.on)} disabled={!net} onChange={(on) => void act('netSet', { on })} />
        {!user && <Row title={t('desk.netAccountFirst')} end={<Button onClick={() => go({ setting: 'account' })}>{t('desk.setUp')}</Button>} />}
      </Card>
      {net?.on && (
        <>
          <Card>
            {user && <Row title={t(STATES[net.state])} />}
            {user && hub && (
              <Row
                title={shownName(user)} text={<span className="selectable">{hub.self.code}</span>}
                end={<Button icon="copy" onClick={() => void copy(`${user} ${hub.self.code}`)}>{t('desk.copy')}</Button>}
              />
            )}
          </Card>
          <Card>
            <Row
              icon="node"
              title={t('desk.servers')}
              text={String(net.servers?.length ?? 0)}
              end={<Icon name="forward" size={18} />}
              onClick={() => go({ setting: 'servers' })}
            />
          </Card>
          {net.directory && <Directory dir={net.directory} />}
          <Relays list={net.relayList} />
        </>
      )}
    </>
  );
}
