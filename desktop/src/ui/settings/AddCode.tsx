import { useEffect, useState } from 'react';

import type { Answer, AppState, QrKind } from '../../shared/api.ts';
import { act, quietly } from '../act.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { QrCode } from '../parts/QrCode.tsx';
import { Card } from '../parts/Row.tsx';
import { Tabs } from '../parts/Tabs.tsx';
import { shownName } from '../web.ts';

type Code = Answer<'qrShow'>;

/** A code that another phone scans: to become friends, or to join this account. */
export function AddCode({ app: { nearby } }: { app: AppState }) {
  const { go } = useNav();
  const [kind, setKind] = useState<QrKind>('f');
  const [round, setRound] = useState(0);
  const [code, setCode] = useState<Code | null>(null);
  const [ended, setEnded] = useState(false);
  const needsAccount = kind === 'd' && !nearby?.account;
  const ready = Boolean(nearby) && !needsAccount;

  // Leaving the page, or the other tab, hides the code.
  useEffect(() => (ready ? () => quietly('qrHide', kind) : undefined), [kind, ready]);
  useEffect(() => {
    let live = true;
    let timer: ReturnType<typeof setTimeout> | undefined;
    setCode(null);
    setEnded(false);
    if (ready) {
      void act('qrShow', kind).then((shown) => {
        if (!live) return;
        setCode(shown);
        if (!shown) setEnded(true);
        else timer = setTimeout(() => setEnded(true), Math.max(0, shown.until - Date.now()));
      });
    }
    return () => {
      live = false;
      clearTimeout(timer);
    };
  }, [kind, ready, round]);

  if (!nearby) return null;
  const name = kind === 'd' && nearby.account ? shownName(nearby.account.user) : shownName(nearby.name);
  return (
    <>
      <Tabs
        label={t('desk.addByCode')} value={kind} onChange={setKind}
        options={[{ value: 'f', label: t('desk.addFriendTab') }, { value: 'd', label: t('desk.addOwnTab') }]}
      />
      <Card>
        <div className="codePlace">
          {needsAccount && (
            <>
              <p>{t('desk.codeNeedsAccount')}</p>
              <Button kind="primary" onClick={() => go({ setting: 'account' })}>{t('desk.setUp')}</Button>
            </>
          )}
          {ready && !ended && code && (
            <>
              <QrCode rows={code.rows} label={t('desk.qrLabel', { name })} />
              <p>{t('desk.codeScan')}</p>
            </>
          )}
          {ready && ended && <Button kind="primary" onClick={() => setRound(round + 1)}>{t('desk.codeNew')}</Button>}
        </div>
      </Card>
    </>
  );
}
