import { useEffect, useState } from 'react';

import type { Connection } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Empty } from '../parts/Empty.tsx';

const START_MS = 12_000;

/** In place of the whole window while GhostDesk does not answer. It goes away by itself. */
export function Offline({ connection }: { connection: Connection }) {
  const [starting, setStarting] = useState(false);
  useEffect(() => {
    if (!starting) return undefined;
    const timer = setTimeout(() => setStarting(false), START_MS);
    return () => clearTimeout(timer);
  }, [starting]);
  if (connection === 'starting') return <main className="whole"><Empty mood="searching" title={t('desk.looking')} /></main>;
  if (connection === 'refused') return <main className="whole"><Empty mood="offline" title={t('desk.refusedTitle')} text={t('desk.refusedText')} /></main>;
  const start = async () => {
    setStarting(true);
    if (!await act('startHost')) setStarting(false);
  };
  return (
    <main className="whole">
      <Empty mood={starting ? 'working' : 'offline'} title={t(starting ? 'desk.startingHost' : 'desk.downTitle')} text={starting ? undefined : t('desk.downText')}>
        <Button kind="primary" size="large" icon="power" disabled={starting} onClick={() => void start()}>{t('desk.startHost')}</Button>
      </Empty>
    </main>
  );
}
