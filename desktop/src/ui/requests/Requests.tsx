import { useEffect, useRef, useState } from 'react';

import type { AppState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { askWords, requestQueue } from '../devices/deviceModel.ts';
import type { Ask } from '../devices/deviceModel.ts';
import { size } from '../format.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Tile } from '../parts/Row.tsx';

const SETTLE_MS = 500; // a request that has just appeared takes no click

function answer(ask: Ask, accept: boolean) {
  if (ask.kind === 'prompt') void act('prompt', ask.id, accept);
  else if (ask.kind === 'access') void act('accessAnswer', ask.id, accept);
  else void act('transferAnswer', ask.id, accept);
}

/** The oldest request that waits, above everything. Escape does not answer it, and it takes no focus. */
export function Requests({ app }: { app: AppState }) {
  const order = useRef<string[]>([]);
  const [answered, setAnswered] = useState<string[]>([]);
  const [settled, setSettled] = useState('');
  const queue = requestQueue(app, order.current).filter((ask) => !answered.includes(ask.id));
  const ids = queue.map((ask) => ask.id).join(' ');
  const first = queue[0];
  const id = first?.id ?? '';

  useEffect(() => { order.current = ids ? ids.split(' ') : []; }, [ids]);
  useEffect(() => {
    if (!id) return undefined;
    const timer = setTimeout(() => setSettled(id), SETTLE_MS);
    return () => clearTimeout(timer);
  }, [id]);

  if (!first) return null;
  const ready = settled === id;
  const words = askWords(first, app.nearby, size, app.hub?.services.walkie?.channel?.name);
  const choose = (accept: boolean) => {
    if (!ready) return;
    setAnswered((list) => [...list.slice(-20), id]); // gone at once; the host says the rest
    answer(first, accept);
  };
  return (
    <section key={id} className="request" role="alertdialog" aria-labelledby="requestTitle" aria-describedby="requestInfo">
      <Tile icon={words.icon} />
      <div className="requestWords">
        <h2 id="requestTitle" dir="auto">{words.title}</h2>
        <p id="requestInfo" dir="auto">
          {words.info.join(' · ')}
          {words.warning && <strong className="warn">{words.warning}</strong>}
        </p>
      </div>
      <div className={ready ? 'requestButtons' : 'requestButtons settling'}>
        {queue.length > 1 && <span className="requestMore">{t('desk.moreWaiting', { count: queue.length - 1 })}</span>}
        <Button aria-disabled={!ready} onClick={() => choose(false)}>{words.no}</Button>
        <Button kind="primary" aria-disabled={!ready} onClick={() => choose(true)}>{words.yes}</Button>
      </div>
    </section>
  );
}
