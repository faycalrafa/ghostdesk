// A call goes on when its page is left: a line on top names it and leads back.

import { useEffect, useState } from 'react';

import type { Call } from '../../shared/api.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { Button } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { shownName } from '../web.ts';

export function duration(ms: number): string {
  const all = Math.floor(ms / 1000);
  const two = (n: number) => String(n).padStart(2, '0');
  const hours = Math.floor(all / 3600);
  return `${hours ? `${hours}:` : ''}${two(Math.floor(all / 60) % 60)}:${two(all % 60)}`;
}

/** How long the call has been open, or that it still rings. */
export function useCallTime(call: Call): string {
  const [now, setNow] = useState(Date.now);
  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), 1000);
    return () => clearInterval(timer);
  }, []);
  if (call.looking) return t('desk.finding', { name: call.name });
  if (call.state === 'open') return duration(Math.max(0, now - call.since));
  if (call.mode === 'screen' && !call.incoming) return t('desk.askingName', { name: shownName(call.name) });
  return t('desk.callRinging');
}

export function CallBar({ call }: { call: Call }) {
  const { go } = useNav();
  const time = useCallTime(call);
  return (
    <div className="linkBar callBar">
      <Icon name="call" size={18} />
      <span dir="auto">{t('desk.callWith', { name: shownName(call.name) })} · {time}</span>
      <Button onClick={() => go({ call: true })}>{t('desk.callBack')}</Button>
    </div>
  );
}
