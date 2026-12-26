import type { ReactNode } from 'react';

import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { IconButton } from '../parts/Button.tsx';

interface ListPaneProps { title: string; onBack?: () => void; actions?: ReactNode; foot?: ReactNode; children: ReactNode }

/** The list between the rail and the content. */
export function ListPane({ title, onBack, actions, foot, children }: ListPaneProps) {
  return (
    <aside className="listPane" aria-label={title}>
      <header className="listHead">
        {onBack && <IconButton icon="arrowBack" label={t('hub.back')} onClick={onBack} />}
        <h1>{title}</h1>
        {actions && <div className="listActions">{actions}</div>}
      </header>
      <div className="listBody">{children}</div>
      {foot}
    </aside>
  );
}

/** The top line of a page. Back leads to the list on a narrow window, or to `onBack` where there is one. */
export function PageHead({ onBack, children }: { onBack?: () => void; children: ReactNode }) {
  const { wide, go } = useNav();
  const back = onBack ?? (wide ? undefined : () => go({ opened: false }));
  return (
    <header className="pageHead">
      {back && <IconButton icon="arrowBack" label={t('hub.back')} onClick={back} />}
      {children}
    </header>
  );
}

/** The same for a page that is about one feature. */
export function PageTitle({ title, text, onBack, end }: { title: string; text?: string | undefined; onBack?: () => void; end?: ReactNode }) {
  return (
    <PageHead {...(onBack ? { onBack } : {})}>
      <div className="headWords">
        <h1 dir="auto">{title}</h1>
        {text && <p className="headState" dir="auto"><span>{text}</span></p>}
      </div>
      {end && <div className="headEnd">{end}</div>}
    </PageHead>
  );
}

export function Layout({ rail, list, children, bar }: { rail: ReactNode; list: ReactNode; children: ReactNode; bar?: ReactNode }) {
  const { place } = useNav();
  return (
    <div className={place.opened ? 'layout opened' : 'layout'}>
      {rail}
      {list}
      <main className="content">
        {children}
        {bar}
      </main>
    </div>
  );
}
