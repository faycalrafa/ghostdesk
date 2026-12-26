import { useState } from 'react';

import type { HubState } from '../../shared/api.ts';
import { act } from '../act.ts';
import { t } from '../i18n.ts';
import { Button } from '../parts/Button.tsx';
import { Icon } from '../parts/Icon.tsx';
import { linkBanner, shownName } from '../web.ts';

/** The direct Wi-Fi connection while it opens, and why it did not. */
export function LinkBar({ hub }: { hub: HubState | null }) {
  const [closed, setClosed] = useState('');
  const link = hub?.services.link;
  const said = linkBanner(link);
  if (!link || !said) return null;
  const key = `${link.device} ${link.why}`;
  if (!said.opening && key === closed) return null;
  const name = shownName(link.name || hub?.devices.find((device) => device.id === link.device)?.name);
  return (
    <div className="linkBar" role="status">
      <Icon name={said.opening ? 'link' : 'warning'} size={18} />
      <span dir="auto">{t(said.key, { name })}</span>
      {said.opening
        ? <Button onClick={() => { setClosed(''); void act('linkCancel'); }}>{t('conn.cancel')}</Button>
        : <Button onClick={() => setClosed(key)}>{t('toast.dismiss')}</Button>}
    </div>
  );
}
