import { useEffect, useRef, useState } from 'react';

import type { AppState, HubState, NodeLine } from '../../shared/api.ts';
import { act, copy } from '../act.ts';
import { fullDay, shortWhen, time } from '../format.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Sheet } from '../parts/Dialog.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { shownName } from '../web.ts';

const WHY_ITEMS = ['disk', 'memory', 'metered', 'master', 'uplink', 'program', 'ports'];

/** What one line says. The device is named where it is known, else its code stands. */
export function lineWords({ ev, device, why }: NodeLine, hub: HubState | null): string {
  const known = hub?.devices.find((one) => one.code === device);
  const who = { device: known ? shownName(known.name) : device ?? '' };
  switch (ev) {
    case 'kept': return device ? t('desk.nodeEv.keptFrom', who) : t('desk.nodeEv.kept');
    case 'delivered': return device ? t('desk.nodeEv.deliveredTo', who) : t('desk.nodeEv.delivered');
    case 'expired': return t(why === 'full' ? 'desk.nodeEv.expiredFull' : why === 'cleared' ? 'desk.nodeEv.expiredCleared' : 'desk.nodeEv.expired');
    case 'refused': return t('desk.nodeEv.refused', { why: why === 'full' || why === 'limit' ? t(`desk.nodeEv.${why}`) : why ?? '' });
    case 'unfit': return t('desk.nodeEv.unfit', { why: why && WHY_ITEMS.includes(why) ? t(`desk.nodeWhy.${why}`) : why ?? '' });
    case 'on': case 'off': case 'done': case 'node': case 'lost': case 'passing': return t(`desk.nodeEv.${ev}`, who);
    default: return ev;
  }
}

/** Newest first, as given. */
export function LogRows({ lines, hub }: { lines: NodeLine[]; hub: HubState | null }) {
  return lines.map((line, i) => (
    <Row key={`${line.at}-${line.ev}-${line.job ?? line.device ?? i}`} title={lineWords(line, hub)} end={<span className="rowText" title={fullDay(line.at)}>{shortWhen(line.at)}</span>} />
  ));
}

/** The whole log: what the host gave, and older lines as the end comes into view. */
export function NodeLog({ app: { hub }, log, onClose }: { app: AppState; log: NodeLine[]; onClose: () => void }) {
  const [lines, setLines] = useState(() => [...log].reverse());
  const [more, setMore] = useState(true);
  const end = useRef<HTMLDivElement>(null);
  useEffect(() => {
    const oldest = lines.at(-1);
    if (!more || !oldest || !end.current) return;
    let asked = false;
    const seen = new IntersectionObserver(([entry]) => {
      if (!entry?.isIntersecting || asked) return;
      asked = true;
      void act('nodeLog', oldest.at).then((answer) => {
        const older = answer?.log ?? [];
        if (older.length) setLines((now) => [...now, ...[...older].reverse()]);
        else setMore(false);
      });
    });
    seen.observe(end.current);
    return () => seen.disconnect();
  }, [lines, more]);
  const text = () => lines.map((line) => `${fullDay(line.at)} ${time(line.at)}  ${lineWords(line, hub)}`).join('\n');
  return (
    <Sheet title={t('desk.nodeLog')} onClose={onClose} foot={<Button icon="copy" onClick={() => void copy(text())}>{t('desk.copy')}</Button>}>
      <Card>
        <LogRows lines={lines} hub={hub} />
      </Card>
      <div ref={end} />
    </Sheet>
  );
}
