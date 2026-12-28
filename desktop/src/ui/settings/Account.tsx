import { useRef, useState } from 'react';

import type { AppState } from '../../shared/api.ts';
import { act, copy, say } from '../act.ts';
import { deviceIcon } from '../devices/deviceModel.ts';
import { day } from '../format.ts';
import { t } from '../i18n.ts';
import { Avatar } from '../parts/Avatar.tsx';
import { Button } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { shownName } from '../web.ts';
import { AccountDialog } from './AccountDialog.tsx';
import { FILE_MAX, FaceDialog } from './FaceDialog.tsx';

type Asking = { kind: 'edit' | 'remove' } | { kind: 'unpair'; id: string; name: string } | null;

export function Account({ app: { nearby, hub } }: { app: AppState }) {
  const [asking, setAsking] = useState<Asking>(null);
  const [chosen, setChosen] = useState<File | null>(null);
  const picker = useRef<HTMLInputElement>(null);
  if (!nearby) return null;
  const { account, pairedDevices } = nearby;
  const close = () => setAsking(null);
  const face = hub?.self.face; // absent from a host before 3.2
  const ownName = account ? shownName(account.user) : nearby.name;
  return (
    <>
      <Card title={t('desk.accountTitle')} note={t('desk.accountText')}>
        {face !== undefined && (
          <Row
            lead={<Avatar name={ownName} person="self" face={face} />} title={ownName} text={t('desk.faceNote')}
            end={(
              <>
                {face && <Button kind="danger" onClick={() => void act('faceClear')}>{t('desk.faceRemove')}</Button>}
                <Button onClick={() => picker.current?.click()}>{t('desk.facePick')}</Button>
                <input
                  ref={picker} type="file" accept="image/*" hidden
                  onChange={(event) => {
                    const file = event.target.files?.[0];
                    event.target.value = '';
                    if (file && file.size > FILE_MAX) say(t('desk.faceBad'));
                    else if (file) setChosen(file);
                  }}
                />
              </>
            )}
          />
        )}
        <Row
          icon="person" title={account ? shownName(account.user) : t('desk.notSetUp')} text={t(account ? 'desk.passkeySet' : 'desk.setUpText')}
          end={(
            <>
              {account && <Button kind="danger" onClick={() => setAsking({ kind: 'remove' })}>{t('desk.unpair')}</Button>}
              <Button kind={account ? 'plain' : 'primary'} onClick={() => setAsking({ kind: 'edit' })}>{t(account ? 'desk.change' : 'desk.setUp')}</Button>
            </>
          )}
        />
      </Card>
      <Card title={t('desk.myDevices')} note={t('desk.unpairText')}>
        {pairedDevices.length === 0 && <Row title={t('desk.noPaired')} text={t('desk.noPairedText')} />}
        {pairedDevices.map((device) => (
          <Row
            key={device.id} icon={deviceIcon(hub?.devices.find((entry) => entry.id === device.id) ?? device)} title={shownName(device.name)}
            text={`${device.code} · ${t('desk.pairedSince', { date: day(device.since * 1000) })}`}
            end={<Button kind="danger" onClick={() => setAsking({ kind: 'unpair', id: device.id, name: shownName(device.name) })}>{t('desk.unpair')}</Button>}
          />
        ))}
      </Card>
      <Card title={t('hub.computer')} note={t('desk.ownCodeText')}>
        <Row icon="computer" title={nearby.name} end={<button type="button" className="codeChip" title={t('desk.copyCode')} onClick={() => void copy(nearby.code)}>{nearby.code}</button>} />
      </Card>
      {chosen && <FaceDialog file={chosen} onClose={() => setChosen(null)} />}
      {asking?.kind === 'edit' && <AccountDialog user={account?.user ?? nearby.suggestedUser} changing={Boolean(account)} onClose={close} />}
      {asking?.kind === 'remove' && (
        <Dialog title={t('desk.accountRemoveAsk')} confirm={t('desk.unpair')} danger onClose={close} onConfirm={() => { close(); void act('accountRemove'); }}>
          <p>{t('desk.accountRemoveText')}</p>
        </Dialog>
      )}
      {asking?.kind === 'unpair' && (
        <Dialog title={t('desk.unpairAsk', { name: asking.name })} confirm={t('desk.unpair')} danger onClose={close} onConfirm={() => { close(); void act('unpair', asking.id); }}>
          <p>{t('desk.unpairText')}</p>
        </Dialog>
      )}
    </>
  );
}
