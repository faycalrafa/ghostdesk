import { useEffect, useState } from 'react';

import type { TrafficRow } from '../../shared/api.ts';
import { size } from '../format.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Sheet } from '../parts/Dialog.tsx';
import type { IconName } from '../parts/Icon.tsx';
import { Card, Row } from '../parts/Row.tsx';
import { shownName } from '../web.ts';

export interface TrafficData {
  rows: TrafficRow[];
  rate: { in: number; out: number };
}

const EMPTY: TrafficData = { rows: [], rate: { in: 0, out: 0 } };
const CONTENTS = new Set(['message', 'stream']);
const VIAS = new Set(['relay', 'lan', 'tailnet', 'bluetooth', 'internet', 'master']);
const STATUSES = new Set(['active', 'waiting', 'delivered', 'refused', 'expired', 'ended']);
const ENDED = new Set(['delivered', 'refused', 'expired', 'ended']);

/** The icon and words for one carried item; unknown values stand as given. */
export function trafficWords(row: Pick<TrafficRow, 'kind' | 'content' | 'via' | 'link' | 'status'>) {
  const icon: IconName = row.kind === 'relay' ? 'call' : row.kind === 'keep' || row.kind === 'deliver' ? 'chat' : 'node';
  const content = CONTENTS.has(row.content) ? t(`desk.traffic.${row.content}`) : row.content;
  const via = VIAS.has(row.via) ? t(`desk.via.${row.via}`, { link: row.link }) : row.via;
  const status = STATUSES.has(row.status) ? t(`desk.flow.${row.status}`) : row.status;
  return { icon, content, via, status };
}

function peerLabel(party: { name: string; code: string }): string {
  return party.name ? shownName(party.name) : party.code;
}

function rowText(row: TrafficRow, words: ReturnType<typeof trafficWords>) {
  if (row.via === 'master' && row.link) {
    const at = words.via.indexOf(row.link);
    if (at >= 0) {
      return (
        <>
          {words.content} · {words.via.slice(0, at)}
          <span className="selectable">{row.link}</span>
          {words.via.slice(at + row.link.length)}
        </>
      );
    }
  }
  return (
    <>
      {words.content} · {words.via}
      {row.link && <> · <span className="selectable">{row.link}</span></>}
    </>
  );
}

function TrafficRows({ rows }: { rows: TrafficRow[] }) {
  return rows.map((row) => {
    const words = trafficWords(row);
    const title = row.other ? `${peerLabel(row.peer)} → ${peerLabel(row.other)}` : peerLabel(row.peer);
    return (
      <Row
        key={String(row.id)}
        icon={words.icon}
        title={title}
        text={rowText(row, words)}
        dim={ENDED.has(row.status)}
        end={<span className="rowText">{size(row.in + row.out)} · {words.status}</span>}
      />
    );
  });
}

/** Live traffic carried by this computer. Polls directly without toast on error and never persists data. */
export function Traffic({ initial = EMPTY }: { initial?: TrafficData }) {
  const [data, setData] = useState<TrafficData>(initial);
  const [all, setAll] = useState(false);

  useEffect(() => {
    if (typeof window === 'undefined' || typeof window.ghostdesk?.call !== 'function') return;
    let alive = true;
    const poll = () => {
      if (document.visibilityState !== 'visible') return;
      void window.ghostdesk.call('nodeTraffic').then(
        (next) => {
          if (alive && next && Array.isArray(next.rows) && next.rate) setData(next);
        },
        () => {},
      );
    };
    const onVisible = () => { if (document.visibilityState === 'visible') poll(); };
    poll();
    const timer = setInterval(poll, 2000);
    document.addEventListener('visibilitychange', onVisible);
    return () => {
      alive = false;
      clearInterval(timer);
      document.removeEventListener('visibilitychange', onVisible);
    };
  }, []);

  const active = data.rows.filter((row) => row.status === 'active').length;
  const summary = (
    <Row
      title={t('desk.trafficNow', { down: size(data.rate.in), up: size(data.rate.out) })}
      text={t('desk.trafficCount', { count: active })}
    />
  );

  return (
    <>
      <Card title={t('desk.trafficTitle')} note={t('desk.trafficNote')}>
        {summary}
        {data.rows.length === 0 ? (
          <Row title={t('desk.trafficEmpty')} dim />
        ) : (
          <TrafficRows rows={data.rows.slice(0, 8)} />
        )}
        {data.rows.length > 8 && (
          <div className="row">
            <Button onClick={() => setAll(true)}>{t('desk.nodeShowAll')}</Button>
          </div>
        )}
      </Card>
      {all && (
        <Sheet title={t('desk.trafficTitle')} onClose={() => setAll(false)}>
          <Card>
            {summary}
            <TrafficRows rows={data.rows} />
          </Card>
        </Sheet>
      )}
    </>
  );
}
