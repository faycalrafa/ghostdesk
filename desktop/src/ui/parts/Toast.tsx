import { hush, useSaid } from '../act.ts';
import { t } from '../i18n.ts';
import { IconButton } from './Button.tsx';
import { Icon } from './Icon.tsx';

/** The last thing that was said, for a few seconds. */
export function Toast() {
  const said = useSaid();
  return (
    <div className="toasts" role="status">
      {said && (
        <div key={said.n} className={said.bad ? 'toast bad' : 'toast'}>
          <Icon name={said.bad ? 'warning' : 'check'} size={18} />
          <span dir="auto">{said.text}</span>
          <IconButton icon="close" label={t('toast.dismiss')} size={16} onClick={hush} />
        </div>
      )}
    </div>
  );
}
