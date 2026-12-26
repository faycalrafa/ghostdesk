import { useEffect, useRef, useState } from 'react';

import type { Walkie } from '../../shared/api.ts';
import { act, quietly } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Empty } from '../parts/Empty.tsx';
import { Row } from '../parts/Row.tsx';
import { ListPane } from '../shell/Layout.tsx';
import { SCAN_MS, shownName } from '../web.ts';

const NAME_MAX = 24;
const CALLSIGN_MAX = 16;

function TextDialog({ title, label, confirm, value, max, empty = false, onClose, onText }: {
  title: string; label: string; confirm: string; value: string; max: number; empty?: boolean; onClose: () => void; onText: (text: string) => void;
}) {
  const [text, setText] = useState(value);
  const field = useRef<HTMLInputElement>(null);
  useEffect(() => field.current?.select(), []);
  const length = [...text.trim()].length;
  return (
    <Dialog
      title={title} confirm={confirm} ready={length <= max && (empty || length > 0)} onClose={onClose}
      onConfirm={() => {
        onClose();
        onText(text.trim());
      }}
    >
      <label className="field">
        <span className="fieldLabel">{label}</span>
        <input ref={field} className="input" value={text} maxLength={max * 2} autoComplete="off" onChange={(event) => setText(event.target.value)} />
      </label>
    </Dialog>
  );
}

/** The host looks for channels only while this page asks it to. */
function useScan(on: boolean) {
  useEffect(() => {
    if (!on) return undefined;
    const ask = () => { if (!document.hidden) quietly('walkieScan'); };
    ask();
    const timer = setInterval(ask, SCAN_MS);
    return () => clearInterval(timer);
  }, [on]);
}

/** The list: the switch, the channels in reach, an own one, and the callsign. */
export function WalkieList({ walkie }: { walkie: Walkie }) {
  const { go, wide } = useNav();
  const [asking, setAsking] = useState<'channel' | 'callsign' | ''>('');
  const { on, channels } = walkie;
  // A live talk from a chat is no channel of this list, and opening or joining one would end it.
  const channel = walkie.channel?.direct ? null : walkie.channel;
  useScan(on && !walkie.channel);
  const enter = async (call: Promise<unknown>) => { if (await call) go({ tab: 'chats', channels: true, opened: true }); };
  return (
    <ListPane
      title={t('desk.channels')}
      onBack={() => go({ channels: false, opened: false })}
      actions={<input type="checkbox" role="switch" className="switch bigSwitch" checked={on} aria-label={t('hub.walkie.title')} onChange={(event) => void act('walkieOn', event.target.checked)} />}
      foot={on && (
        <footer className="ownComputer">
          <button type="button" className="ownWords" onClick={() => setAsking('callsign')}>
            <span className="rowText">{t('desk.callsign')}</span>
            <span className="ownName" dir="auto">{shownName(walkie.callsign)}</span>
          </button>
        </footer>
      )}
    >
      {channel && (
        <section><Row icon="radio" presence="busy" title={shownName(channel.name)} text={t('desk.youAreIn')} current onClick={() => go({ opened: true })} /></section>
      )}
      {on && !walkie.channel && (
        <>
          <Button kind="primary" size="large" icon="plus" className="openChannel" onClick={() => setAsking('channel')}>{t('hub.walkie.open')}</Button>
          <section aria-label={t('hub.walkie.reach')}>
            <h2 className="listTitle">{t('hub.walkie.reach')}</h2>
            {channels.length === 0 && <Empty small mood="searching" title={t('hub.walkie.none')} />}
            {channels.map((found) => (
              <Row
                key={`${found.device} ${found.channel}`} icon="radio" title={shownName(found.name)}
                text={`${shownName(found.owner)} · ${t('hub.walkie.count', { count: found.count })}`}
                end={<Button onClick={() => void enter(act('walkieJoin', found.device, found.channel))}>{t('hub.walkie.join')}</Button>}
              />
            ))}
          </section>
        </>
      )}
      {!on && !wide && (
        <Empty mood="sleep" title={t('desk.walkieOff')} text={t('hub.walkie.off')}>
          <Button kind="primary" size="large" icon="power" onClick={() => void act('walkieOn', true)}>{t('desk.turnOn')}</Button>
        </Empty>
      )}
      {asking === 'channel' && (
        <TextDialog
          title={t('hub.walkie.open')} label={t('hub.walkie.name')} confirm={t('hub.walkie.open')} value="" max={NAME_MAX} onClose={() => setAsking('')}
          onText={(name) => void enter(act('walkieCreate', name))}
        />
      )}
      {asking === 'callsign' && (
        <TextDialog
          title={t('desk.callsign')} label={t('desk.callsignText')} confirm={t('hub.folders.save')} value={walkie.callsign} max={CALLSIGN_MAX} empty onClose={() => setAsking('')}
          onText={(name) => void act('walkieCallsign', name)}
        />
      )}
    </ListPane>
  );
}
